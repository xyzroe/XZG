// Radio identity cache per UART (RAM only), see radio_info.h.
#include "radio_info.h"
#include <stdlib.h>
#include "uarts.h"
#include "zb_ctl.h"
#include "events.h"
#include "sdkconfig.h"
#if CONFIG_XZG_ZIGBEE
#include "zigbee_glue.h"
#include "xzg_zigbee.h"
#include "zb_autodetect.h"
#include "driver/uart.h"
#endif
#include "zb_ash_codec.h"
#include "zb_radio_fw.h"
#include "radio_flash.h"
#include "board.h"
#include "esp_log.h"
#include "nvs.h"
#include <string.h>
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <stdio.h>
#include <string.h>

extern ThisConfigStruct hwConfig;

static const char *TAG = "radio";

typedef struct
{
    uart_role_t role;
    bool valid;        // the last probe got an answer
    bool tried;        // at least one probe ran
    bool busy;         // background job queued / running
    bool from_boot;    // the current data comes from the boot fill
    const char *err;   // reason of the last failure
    char model[40];    // chip model ("" = not identified)
    char model_err[24];
    char ieee[24];
    char fw[40];       // firmware version for display
    uint32_t fw_rev;   // Z-Stack CodeRevision
    char proto[24];    // ZNP major.minor.maint / "EZSP v13"
    int product;       // ZNP product id / EZSP stack type
    int transport;
    int cap;
    int rtt;
    int build;         // EZSP VERSION_INFO build
    char board[33];    // EZSP MFG_BOARD_NAME
    char mfg[33];      // EZSP MFG_STRING
    char bl[16];       // Gecko bootloader version "2.04.02"
    bool boot_only;    // only the Gecko bootloader answers: no application image
    uint8_t fw_type;   // zb_fw_type_t of a Spinel / CPC probe (0 = none ran or no answer)
    char fw_ver[40];   // version reported by that probe
    int baud;          // baud the radio answered at (0 = not measured)
    int64_t ts_ms;     // uptime of the last successful update
    int64_t model_ts_ms;
} ri_t;

static ri_t s_ri[RADIO_UARTS];
static SemaphoreHandle_t s_data;  // short: protects s_ri
static SemaphoreHandle_t s_probe; // long: one firmware probe at a time
static portMUX_TYPE s_job_mux = portMUX_INITIALIZER_UNLOCKED;
static bool s_task_on;           // the task lives only while there are jobs
static uint32_t s_jobs;          // bit idx: identify, bit 4+idx: refresh, bit 8: boot fill

#define JOB_IDENTIFY(i) (1u << (i))
#define JOB_REFRESH(i) (1u << (4 + (i)))
#define JOB_BOOT (1u << 8)

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static bool idx_ok(int idx) { return idx >= 0 && idx < RADIO_UARTS; }
static void fl_load(void);
static struct
{
    char type[12], ver[24], chip[24]; // chip: ROM-loader model of the last flash (raw role after a reboot: no probe gives it)
} s_fl[2];
// chip model only through a ROM loader: TI BSL (Z-Stack) / Espressif ROM (ZBOSS on ESP32-H2/C6)
static bool has_model_rom(uart_role_t r) { return r == UART_ROLE_ZSTACK || r == UART_ROLE_ZBOSS; }

static const char *role_name(uart_role_t r)
{
    return r == UART_ROLE_RAW || r >= UART_ROLE_MAX ? "raw" : zb_radio_proto_name(zb_ctl_proto(r));
}

static bool uart_running(int idx)
{
    uart_stats_t st;
    return uarts_stats(idx, &st);
}

static void ri_clear_identity(ri_t *t)
{
    uart_role_t r = t->role;
    memset(t, 0, sizeof(*t));
    t->role = r;
    t->build = -1;
}

// ZNP: wait until the application answers again (after a reset / BSL session).
static bool znp_wait_app(const zb_radio_io_t *io, int ms)
{
    int64_t dl = now_ms() + ms;
    while (now_ms() < dl)
    {
        if (zb_radio_znp_ping(io, NULL))
        {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    return false;
}

static bool probe_zstack(const zb_radio_io_t *io, ri_t *t)
{
    uint16_t cap = 0;
    znp_version_t v;
    int64_t t0 = now_ms();
    if (!zb_radio_znp_ping(io, &cap))
    {
        return false;
    }
    t->cap = cap;
    t->rtt = (int)(now_ms() - t0);
    if (zb_radio_znp_version(io, &v))
    {
        t->transport = v.transport;
        t->product = v.product;
        t->fw_rev = v.rev;
        snprintf(t->proto, sizeof(t->proto), "%u.%u.%u", v.major, v.minor, v.maint);
        if (v.has_rev)
            snprintf(t->fw, sizeof(t->fw), "%lu", (unsigned long)v.rev);
        else
            snprintf(t->fw, sizeof(t->fw), "%s", t->proto);
    }
    uint8_t ie[8];
    if (zb_radio_znp_ieee(io, ie, NULL))
    {
        zb_radio_ieee_str(ie, t->ieee, sizeof(t->ieee));
    }
    return true;
}

static bool zboss_try(const zb_radio_io_t *io, ri_t *t)
{
    zb_radio_info_t r;
    int64_t t0 = now_ms();
    if (!zb_radio_probe(io, ZB_RADIO_ZBOSS, false, &r))
    {
        return false;
    }
    t->rtt = (int)(now_ms() - t0);
    snprintf(t->fw, sizeof(t->fw), "%s", r.fw[0] ? r.fw + (strncmp(r.fw, "ZBOSS ", 6) ? 0 : 6) : "");
    snprintf(t->proto, sizeof(t->proto), "ZBOSS NCP %lu", (unsigned long)r.zboss.protocol);
    zb_radio_ieee_str(r.ieee, t->ieee, sizeof(t->ieee));
    return true;
}

static const int s_scan_bauds[] = {115200, 460800, 921600, 230400, 57600};
static int cfg_baud(int idx) { return (idx == 0 ? hwConfig.uart1.baudRate : hwConfig.uart2.baudRate) * 9600; }

// Z-Stack: no answer at the configured baud (e.g. a 115200 image flashed with a 460800 setting): try 115200 and
// 460800; a baud that answers is kept (runtime + config), else the configured one is restored.
static bool probe_zstack_scan(const zb_radio_io_t *io, int idx, ri_t *t)
{
    int cur = cfg_baud(idx);
    if (probe_zstack(io, t))
    {
        t->baud = cur;
        return true;
    }
    static const int bauds[] = {115200, 460800};
    for (unsigned i = 0; i < sizeof(bauds) / sizeof(bauds[0]); i++)
    {
        int b = bauds[i];
        if (b == cur || !uarts_set_baud(idx, b)) { continue; }
        if (probe_zstack(io, t))
        {
            t->baud = b;
            ESP_LOGW(TAG, "uart%d: Z-Stack at %d baud (cfg %d)", idx + 1, b, cur);
            (idx == 0 ? &hwConfig.uart1 : &hwConfig.uart2)->baudRate = b / 9600;
            saveHwConfig(&hwConfig);
            return true;
        }
    }
    uarts_set_baud(idx, cur);
    return false;
}

// ZBOSS NCP (ESP32-H2/C6) usually runs at 460800 while a fresh raw UART is 115200: no answer at the configured
// baud -> try the usual NCP bauds; a baud that answers is kept (runtime + config), else the original one is restored.
static bool probe_zboss(const zb_radio_io_t *io, int idx, ri_t *t)
{
    int cur = cfg_baud(idx);
    if (zboss_try(io, t))
    {
        t->baud = cur;
        return true;
    }
    static const int bauds[] = {460800, 115200, 921600, 230400};
    for (unsigned i = 0; i < sizeof(bauds) / sizeof(bauds[0]); i++)
    {
        int b = bauds[i];
        if (b == cur || !uarts_set_baud(idx, b))
        {
            continue;
        }
        if (zboss_try(io, t))
        {
            t->baud = b;
            ESP_LOGW(TAG, "uart%d: ZBOSS at %d baud (cfg %d)", idx + 1, b, cur);
            (idx == 0 ? &hwConfig.uart1 : &hwConfig.uart2)->baudRate = b / 9600;
            saveHwConfig(&hwConfig);
            return true;
        }
    }
    uarts_set_baud(idx, cur);
    return false;
}

static void bl_ver_str(uint16_t v, char *out, size_t size)
{
    if (v == 0xFFFF || v == 0)
        out[0] = 0;
    else
        snprintf(out, size, "%u.%02u.%02u", (v >> 12) & 0xF, (v >> 8) & 0xF, v & 0xFF);
}

static void ezsp_fill(ri_t *t, const zb_radio_ezsp_info_t *e, int rtt)
{
    char sv[20];
    ezsp_stack_str(e->stack_ver, sv, sizeof(sv));
    if (e->build >= 0)
        snprintf(t->fw, sizeof(t->fw), "%s build %d", sv, e->build);
    else
        snprintf(t->fw, sizeof(t->fw), "%s", sv);
    snprintf(t->proto, sizeof(t->proto), "EZSP v%u", e->proto);
    t->product = e->stack_type;
    t->build = e->build;
    t->rtt = rtt;
    zb_radio_ieee_str(e->eui64, t->ieee, sizeof(t->ieee));
    snprintf(t->board, sizeof(t->board), "%s", e->board);
    snprintf(t->mfg, sizeof(t->mfg), "%s", e->mfg);
    bl_ver_str(e->bl_ver, t->bl, sizeof(t->bl));
    if (e->chip[0])
    {
        snprintf(t->model, sizeof(t->model), "%s", e->chip);
        t->model_err[0] = 0;
        t->model_ts_ms = now_ms();
    }
    t->boot_only = false;
}

static bool ezsp_try(const zb_radio_io_t *io, ri_t *t)
{
    zb_radio_ezsp_info_t e;
    int64_t t0 = now_ms();
    if (!zb_radio_ezsp_probe(io, &e))
    {
        return false;
    }
    ezsp_fill(t, &e, (int)(now_ms() - t0));
    return true;
}

// No answer at the configured baud: try the usual NCP bauds (cheap ASH RST), and the Gecko bootloader menu at 115200.
// A baud that works is kept (runtime + config), the original one is restored when nothing answers.
static bool ezsp_scan(const zb_radio_io_t *io, int idx, ri_t *t)
{
    int cur = cfg_baud(idx);
    bool ok = false;
    for (unsigned i = 0; i < sizeof(s_scan_bauds) / sizeof(s_scan_bauds[0]) && !ok; i++)
    {
        int b = s_scan_bauds[i];
        if (b != cur && !uarts_set_baud(idx, b))
        {
            continue;
        }
        if (b != cur && zb_radio_ezsp_ping(io, 2000) && ezsp_try(io, t))
        {
            t->baud = b;
            ESP_LOGW(TAG, "uart%d: EZSP at %d baud (cfg %d)", idx + 1, b, cur);
            if (b / 9600 <= 255 && b % 9600 == 0)
            {
                (idx == 0 ? &hwConfig.uart1 : &hwConfig.uart2)->baudRate = b / 9600;
                saveHwConfig(&hwConfig);
            }
            ok = true;
            break;
        }
        char ver[16] = "";
        if (b == 115200 && zb_radio_gecko_menu(io, ver, sizeof(ver)))
        {
            snprintf(t->bl, sizeof(t->bl), "%s", ver);
            snprintf(t->fw, sizeof(t->fw), "bootloader only");
            snprintf(t->proto, sizeof(t->proto), "Gecko bootloader");
            t->boot_only = true;
            t->baud = b;
            ESP_LOGW(TAG, "uart%d: only Gecko bootloader v%s", idx + 1, ver);
            ok = true;
        }
    }
    if (!ok)
    {
        uarts_set_baud(idx, cur);
    }
    return ok;
}

static bool probe_ezsp(const zb_radio_io_t *io, int idx, ri_t *t, bool scan)
{
    if (ezsp_try(io, t))
    {
        t->baud = cfg_baud(idx);
        return true;
    }
    return scan && ezsp_scan(io, idx, t);
}

// Spinel / CPC (OpenThread RCP, multipan) when the role probe got no answer or the UART is raw: configured baud,
// then 460800, 115200. A baud that answers is kept (runtime + config), else the configured one is restored.
static bool probe_fw(const zb_radio_io_t *io, int idx, ri_t *t)
{
    int cur = cfg_baud(idx);
    int bauds[4] = {cur, 0, 0, 0}, n = 1;
    if (cur != 460800) { bauds[n++] = 460800; }
    if (cur != 115200) { bauds[n++] = 115200; }
    zb_radio_fw_t f;
    memset(&f, 0, sizeof(f));
    if (!zb_radio_fw_probe(io, bauds, &f) || f.type == 0)
    {
        uarts_set_baud(idx, cur);
        return false;
    }
    t->fw_type = (uint8_t)f.type;
    // Spinel "openthread-esp32/051e4c4e-43cc05a; esp32h2; <date>": too long for the field -> the version token only
    size_t vl = strlen(f.ver);
    const char *sc = vl >= sizeof(t->fw_ver) ? strchr(f.ver, ';') : NULL;
    if (sc) { vl = (size_t)(sc - f.ver); }
    snprintf(t->fw_ver, sizeof(t->fw_ver), "%.*s", (int)(vl < sizeof(t->fw_ver) ? vl : sizeof(t->fw_ver) - 1), f.ver);
    t->baud = f.baud ? f.baud : cur;
    if (t->baud != cur && t->baud % 9600 == 0 && t->baud / 9600 <= 255)
    {
        (idx == 0 ? &hwConfig.uart1 : &hwConfig.uart2)->baudRate = t->baud / 9600;
        saveHwConfig(&hwConfig);
    }
    ESP_LOGI(TAG, "uart%d: fw type %d \"%s\" at %d baud", idx + 1, f.type, t->fw_ver, t->baud);
    return true;
}

// One probe of UART idx. identify: TI BSL chip model first (disruptive). Returns NULL or the failure reason.
// fwprobe: Spinel / CPC when the role probe gets no answer, and the only probe of a raw UART (never at boot).
static const char *run_probe(int idx, bool identify, bool from_boot, int wait_ms, bool fwprobe)
{
    xSemaphoreTake(s_data, portMAX_DELAY);
    uart_role_t role = s_ri[idx].role;
    xSemaphoreGive(s_data);
    fwprobe = fwprobe && !from_boot;
    if (role == UART_ROLE_RAW && !fwprobe)
    {
        return "raw";
    }
    if (radio_flash_busy(idx))
    {
        return "busy"; // a radio firmware job owns the UART
    }
    if (!uart_running(idx))
    {
        return "off";
    }
    if (xSemaphoreTake(s_probe, pdMS_TO_TICKS(wait_ms)) != pdTRUE)
    {
        return "busy";
    }
    if (!uarts_probe_begin(idx))
    {
        xSemaphoreGive(s_probe);
        return "busy"; // bridge client / flash mode / WS pipe
    }
    xSemaphoreTake(s_data, portMAX_DELAY);
    ri_t t = s_ri[idx];
    xSemaphoreGive(s_data);

    bool ok;
    zb_radio_io_t io;
    zb_ctl_io(idx, &io);
    if (identify && (role == UART_ROLE_ZSTACK || role == UART_ROLE_ZBOSS))
    {
        // chip model from the ROM loader (TI BSL / Espressif ROM): the running stack does not report it
        char model[40] = "";
        uint8_t ie[8] = {0};
        bool can = zb_ctl_can_bsl(idx);
        zb_ctl_busy(idx, true); // manual pin forcing refused for the whole BSL session
        bool got = can && (role == UART_ROLE_ZSTACK ? zb_radio_ti_identify(&io, model, sizeof(model), ie)
                                                    : zb_radio_esp_identify(&io, model, sizeof(model), cfg_baud(idx)));
        zb_ctl_busy(idx, false);
        if (got)
        {
            snprintf(t.model, sizeof(t.model), "%s", model);
            char ieee[24];
            zb_radio_ieee_str(ie, ieee, sizeof(ieee));
            if (ieee[0]) { snprintf(t.ieee, sizeof(t.ieee), "%s", ieee); }
            t.model_err[0] = 0;
            t.model_ts_ms = now_ms();
        }
        else
        {
            snprintf(t.model_err, sizeof(t.model_err), "%s", can ? "no BSL answer" : "no BSL lines");
        }
        if (can && role == UART_ROLE_ZSTACK && !znp_wait_app(&io, 8000))
        {
            ESP_LOGW(TAG, "uart%d: no Z-Stack after BSL", idx + 1);
        }
        else if (can && role == UART_ROLE_ZBOSS)
        {
            vTaskDelay(pdMS_TO_TICKS(1000)); // NCP boot after "run"
        }
    }
    if (role == UART_ROLE_ZSTACK)
    {
        ok = probe_zstack_scan(&io, idx, &t);
    }
    else if (role == UART_ROLE_ZBOSS)
    {
        ok = probe_zboss(&io, idx, &t);
    }
    else if (role == UART_ROLE_EZSP)
    {
        ok = probe_ezsp(&io, idx, &t, from_boot);
    }
    else
    {
        ok = false; // raw: only the firmware-type probe below
    }
    t.fw_type = 0;
    t.fw_ver[0] = 0;
    if (!ok && fwprobe && probe_fw(&io, idx, &t) && role == UART_ROLE_RAW)
    {
        ok = true;
        t.fw[0] = 0;
        t.proto[0] = 0;
    }
    uarts_probe_end(idx);
    xSemaphoreGive(s_probe);

    t.tried = true;
    t.valid = ok;
    t.err = ok ? NULL : "timeout";
    if (ok)
    {
        t.ts_ms = now_ms();
        t.from_boot = from_boot;
    }
    xSemaphoreTake(s_data, portMAX_DELAY);
    if (s_ri[idx].role == role) // role unchanged meanwhile
    {
        t.busy = s_ri[idx].busy;
        s_ri[idx] = t;
    }
    xSemaphoreGive(s_data);
    ESP_LOGI(TAG, "uart%d %s: %s %s fw=%s proto=%s", idx + 1, role_name(role), ok ? "ok" : "no answer",
             t.model[0] ? t.model : "?", t.fw, t.proto);
    return ok ? NULL : "timeout";
}

static void set_busy(int idx, bool on)
{
    xSemaphoreTake(s_data, portMAX_DELAY);
    s_ri[idx].busy = on;
    xSemaphoreGive(s_data);
}

static void boot_fill(int idx)
{
    bool identify = true; // BSL once per boot only (it reboots the radio)
    for (int attempt = 0; attempt < 8; attempt++)
    {
        const char *r = run_probe(idx, identify && has_model_rom(s_ri[idx].role), true, 5000, false);
        if (!r && s_ri[idx].role == UART_ROLE_EZSP && !s_ri[idx].ieee[0] && !s_ri[idx].boot_only && attempt < 2)
        {
            // version answered but the follow-up commands timed out (busy ESP at boot): one more full pass
            ESP_LOGW(TAG, "uart%d: partial EZSP id, retry", idx + 1);
            vTaskDelay(pdMS_TO_TICKS(1500));
            continue;
        }
        if (!r || !strcmp(r, "raw") || !strcmp(r, "off"))
        {
            return;
        }
        if (strcmp(r, "busy") != 0)
        {
            identify = false; // the probe ran (BSL included); only retry the app-level part
            if (attempt >= 2)
            {
                return; // 3 real attempts
            }
        }
        vTaskDelay(pdMS_TO_TICKS(!strcmp(r, "busy") ? 5000 : 1500));
    }
}

static void boot_job(void)
{
    vTaskDelay(pdMS_TO_TICKS(1500)); // radios boot together with the ESP32
    for (int i = 0; i < RADIO_UARTS; i++)
    {
        if (s_ri[i].role != UART_ROLE_RAW)
        {
            set_busy(i, true);
            boot_fill(i);
            set_busy(i, false);
            char ev[16];
            snprintf(ev, sizeof(ev), "%d", i + 1);
            events_send("radio", ev);
            radio_event_emit(i + 1, "info", NULL);
        }
    }
}

static void radio_task(void *arg)
{
    for (;;)
    {
        portENTER_CRITICAL(&s_job_mux);
        uint32_t jobs = s_jobs;
        s_jobs = 0;
        s_task_on = jobs != 0;
        portEXIT_CRITICAL(&s_job_mux);
        if (!jobs)
        {
            vTaskDelete(NULL);
        }
        if (jobs & JOB_BOOT)
        {
            boot_job();
        }
        {
            for (int i = 0; i < RADIO_UARTS; i++)
            {
                if (jobs & (JOB_IDENTIFY(i) | JOB_REFRESH(i)))
                {
                    bool ident = (jobs & JOB_IDENTIFY(i)) != 0;
                    for (int w = 0; w < 50 && zb_ctl_is_busy(i); w++) // a manual RESET still running
                    {
                        vTaskDelay(pdMS_TO_TICKS(100));
                    }
                    // after a role change the UART / coordinator restarts: "off"/"busy" are transient, retry;
                    // right after a flash or a reset the radio may still boot: a timeout is retried twice
                    for (int a = 0, to = 0; a < 6; a++)
                    {
                        const char *r = run_probe(i, ident, false, 10000, true);
                        bool again = r && (!strcmp(r, "busy") || !strcmp(r, "off") || (!strcmp(r, "timeout") && to++ < 2));
                        if (!again)
                        {
                            break;
                        }
                        vTaskDelay(pdMS_TO_TICKS(3000));
                    }
                    set_busy(i, false);
                    char ev[16];
                    snprintf(ev, sizeof(ev), "%d", i + 1);
                    events_send("radio", ev); // UI re-reads radioInfo of this UART
                    radio_event_emit(i + 1, "info", NULL);
                }
            }
        }
    }
}

static bool run_job(uint32_t bit)
{
    portENTER_CRITICAL(&s_job_mux);
    s_jobs |= bit;
    bool start = !s_task_on;
    s_task_on = true;
    portEXIT_CRITICAL(&s_job_mux);
    if (start && xTaskCreate(radio_task, "radio_info", 4096, NULL, 3, NULL) != pdPASS)
    {
        portENTER_CRITICAL(&s_job_mux);
        s_jobs = 0;
        s_task_on = false;
        portEXIT_CRITICAL(&s_job_mux);
        ESP_LOGE("radio", "no memory for the task");
        return false;
    }
    return true;
}

static void queue_job(int idx, uint32_t bit)
{
    set_busy(idx, true);
    if (!run_job(bit))
    {
        set_busy(idx, false);
    }
}

void radio_info_start(const ThisConfigStruct *hw)
{
    fl_load();
    if (s_data)
    {
        return;
    }
    s_data = xSemaphoreCreateMutex();
    s_probe = xSemaphoreCreateMutex();
    const UartConfig *u[RADIO_UARTS] = {&hw->uart1, &hw->uart2};
    for (int i = 0; i < RADIO_UARTS; i++)
    {
        s_ri[i].role = u[i]->uartRole < UART_ROLE_MAX ? u[i]->uartRole : UART_ROLE_RAW;
        ri_clear_identity(&s_ri[i]);
        // raw UART (router / RCP image): the chip of the last flash, so the radio card can flash it again
        if (s_ri[i].role == UART_ROLE_RAW && s_fl[i].chip[0]) { snprintf(s_ri[i].model, sizeof(s_ri[i].model), "%s", s_fl[i].chip); }
    }
#if CONFIG_XZG_ZIGBEE
    // local coordinator UART: read the identity ONCE now, before zigbee_glue_start() takes the UART (the running stack
    // does not report the chip model); kept in RAM, shown like a probed UART (radio_info_json)
    int line = zigbee_glue_line();
    if (line >= 1 && line <= RADIO_UARTS && s_ri[line - 1].role != UART_ROLE_RAW)
    {
        int i = line - 1;
        zb_radio_io_t lines;
        zb_ctl_io(i, &lines);
        zb_radio_info_t r;
        bool can = zb_ctl_can_bsl(i);
        zb_ctl_busy(i, true);
        if (s_ri[i].role == UART_ROLE_EZSP && !zbCfg.zbBaud)
        {
            const int b = zb_autodetect_ezsp_baud(i ? UART_NUM_2 : UART_NUM_1, u[i]->txPin, u[i]->rxPin, cfg_baud(i));
            if (b) { zigbee_ezsp_baud_found(b); }
        }
        bool ok = zb_autodetect_identify(i ? UART_NUM_2 : UART_NUM_1, u[i]->txPin, u[i]->rxPin, zigbee_effective_baud(zigbee_adapter_for_role(s_ri[i].role)), s_ri[i].role,
                                         can ? &lines : NULL, &r);
        zb_ctl_busy(i, false);
        ri_t *t = &s_ri[i];
        snprintf(t->model, sizeof(t->model), "%s", r.chip);
        if (r.chip[0]) { t->model_ts_ms = now_ms(); }
        else { snprintf(t->model_err, sizeof(t->model_err), "%s", can ? "no BSL answer" : "no BSL lines"); }
        if (ok)
        {
            const char *fw = r.fw;
            if (!strncmp(fw, "ZBOSS ", 6)) { fw += 6; }
            snprintf(t->fw, sizeof(t->fw), "%.39s", fw);
            zb_radio_ieee_str(r.ieee, t->ieee, sizeof(t->ieee));
            if (s_ri[i].role == UART_ROLE_ZSTACK)
            {
                t->product = r.znp.product;
                t->transport = r.znp.transport;
                t->fw_rev = r.znp.rev;
                snprintf(t->proto, sizeof(t->proto), "%u.%u.%u", r.znp.major, r.znp.minor, r.znp.maint);
                if (r.znp.has_rev) { snprintf(t->fw, sizeof(t->fw), "%lu", (unsigned long)r.znp.rev); }
            }
            else if (s_ri[i].role == UART_ROLE_ZBOSS)
            {
                snprintf(t->proto, sizeof(t->proto), "ZBOSS NCP %lu", (unsigned long)r.zboss.protocol);
            }
            else
            {
                ezsp_fill(t, &r.ezsp, 0);
            }
            t->baud = (int)zigbee_effective_baud(zigbee_adapter_for_role(s_ri[i].role));
            t->ts_ms = now_ms();
        }
        t->valid = ok;
        t->tried = true;
        t->from_boot = true;
    }
#endif
    if (s_ri[0].role != UART_ROLE_RAW || s_ri[1].role != UART_ROLE_RAW)
    {
        run_job(JOB_BOOT);
    }
}

void radio_info_set_role(int idx, uart_role_t role)
{
    if (!idx_ok(idx) || !s_data || role >= UART_ROLE_MAX)
    {
        return;
    }
    xSemaphoreTake(s_data, portMAX_DELAY);
    bool changed = s_ri[idx].role != role;
    if (changed)
    {
        s_ri[idx].role = role;
        ri_clear_identity(&s_ri[idx]);
    }
    xSemaphoreGive(s_data);
    if (changed && role != UART_ROLE_RAW)
    {
        // the cached model belonged to the old role: read it again (ROM loader) where possible, else app-level only
        queue_job(idx, has_model_rom(role) && zb_ctl_can_bsl(idx) ? JOB_IDENTIFY(idx) : JOB_REFRESH(idx));
    }
}

void radio_info_set_ieee(int idx, const uint8_t ieee_le[8])
{
    if (!idx_ok(idx) || !s_data)
    {
        return;
    }
    char h[24];
    zb_radio_ieee_str(ieee_le, h, sizeof(h));
    if (!h[0])
    {
        return;
    }
    xSemaphoreTake(s_data, portMAX_DELAY);
    snprintf(s_ri[idx].ieee, sizeof(s_ri[idx].ieee), "%s", h);
    xSemaphoreGive(s_data);
    char ev[16];
    snprintf(ev, sizeof(ev), "%d", idx + 1);
    events_send("radio", ev);
    radio_event_emit(idx + 1, "info", NULL);
}

void radio_info_invalidate(int idx, bool reread)
{
    if (!idx_ok(idx) || !s_data)
    {
        return;
    }
    xSemaphoreTake(s_data, portMAX_DELAY);
    ri_clear_identity(&s_ri[idx]); // manual RESET / BSL: the chip may be reflashed - nothing cached is trusted any more
    uart_role_t role = s_ri[idx].role;
    xSemaphoreGive(s_data);
    if (reread && role != UART_ROLE_RAW && uart_running(idx)) // local: the coordinator owns the UART (shows its data)
    {
        queue_job(idx, has_model_rom(role) && zb_ctl_can_bsl(idx) ? JOB_IDENTIFY(idx) : JOB_REFRESH(idx));
    }
    else if (reread && role == UART_ROLE_RAW && uart_running(idx)) // explicit re-read (after a radio flash): firmware-type probe
    {
        queue_job(idx, JOB_REFRESH(idx));
    }
    else
    {
        char ev[16];
        snprintf(ev, sizeof(ev), "%d", idx + 1);
        events_send("radio", ev);
        radio_event_emit(idx + 1, "info", NULL);
    }
}

// Local coordinator right after a good flash: the flash job still holds the UART (raw driver at the stack's baud), the
// stack is paused. One app-level read through that io, so board / bootloader / stack type do not wait for a reboot.
void radio_info_reread_held(int idx, const zb_radio_io_t *io, int baud)
{
    if (!idx_ok(idx) || !s_data || !io) { return; }
    xSemaphoreTake(s_data, portMAX_DELAY);
    ri_t t = s_ri[idx];
    xSemaphoreGive(s_data);
    bool ok = false;
    for (int a = 0; a < 3 && !ok; a++) // the new image may still boot
    {
        vTaskDelay(pdMS_TO_TICKS(a ? 1500 : 500));
        ok = t.role == UART_ROLE_EZSP ? ezsp_try(io, &t) : t.role == UART_ROLE_ZSTACK ? probe_zstack(io, &t)
           : t.role == UART_ROLE_ZBOSS ? zboss_try(io, &t) : false;
    }
    if (!ok) { return; } // the running stack's own report stays the fallback (radio_info_json)
    t.tried = t.valid = true;
    t.err = NULL;
    t.baud = baud;
    t.ts_ms = now_ms();
    t.from_boot = false;
    xSemaphoreTake(s_data, portMAX_DELAY);
    if (s_ri[idx].role == t.role)
    {
        t.busy = s_ri[idx].busy;
        s_ri[idx] = t;
    }
    xSemaphoreGive(s_data);
    ESP_LOGI(TAG, "uart%d: re-read after flash: %s %s", idx + 1, t.fw, t.board);
    char ev[16];
    snprintf(ev, sizeof(ev), "%d", idx + 1);
    events_send("radio", ev);
    radio_event_emit(idx + 1, "info", NULL);
}

bool radio_info_identify(int idx, const char **reason)
{
    const char *r = NULL;
    if (!idx_ok(idx) || !s_data)
        r = "bad uart";
    else if (s_ri[idx].role == UART_ROLE_RAW && !zb_ctl_can_bsl(idx) && !s_ri[idx].model[0])
        r = "raw"; // raw: firmware-type probe only on a UART with radio lines or a known chip
    else if (s_ri[idx].role != UART_ROLE_RAW && !has_model_rom(s_ri[idx].role))
        r = "unsupported";
    else if (s_ri[idx].role != UART_ROLE_RAW && !zb_ctl_can_bsl(idx))
        r = "no BSL lines";
    else if (radio_flash_busy(idx))
        r = "busy";
    else if (!uart_running(idx))
        r = "off";
    else if (uarts_clients() > 0 || uarts_flash_mode())
        r = "busy";
    if (reason) { *reason = r; }
    if (r)
    {
        return false;
    }
    queue_job(idx, JOB_IDENTIFY(idx));
    return true;
}

// Last image written by the radio flasher per UART (NVS "radiofw"/"flN" = "type:ver"). A silent image (TI Z-Stack
// router: no UART protocol at all) cannot be probed; radioInfo then reports this record with fwSrc "flashed".

static void fl_load(void)
{
    nvs_handle_t h;
    if (nvs_open("radiofw", NVS_READONLY, &h) != ESP_OK) { return; }
    for (int i = 0; i < 2; i++)
    {
        char k[4] = {'f', 'l', (char)('1' + i), 0}, v[40] = "";
        size_t n = sizeof(v);
        n = sizeof(s_fl[i].chip);
        k[0] = 'c';
        if (nvs_get_str(h, k, s_fl[i].chip, &n) != ESP_OK) { s_fl[i].chip[0] = 0; }
        k[0] = 'f';
        n = sizeof(v);
        char *c = nvs_get_str(h, k, v, &n) == ESP_OK ? strchr(v, ':') : NULL;
        if (!c) { continue; }
        *c = 0;
        snprintf(s_fl[i].type, sizeof(s_fl[i].type), "%.11s", v);
        snprintf(s_fl[i].ver, sizeof(s_fl[i].ver), "%.23s", c + 1);
    }
    nvs_close(h);
}

void radio_info_set_flashed(int idx, const char *type, const char *ver)
{
    if (!idx_ok(idx)) { return; }
    snprintf(s_fl[idx].type, sizeof(s_fl[idx].type), "%.11s", type ? type : "");
    snprintf(s_fl[idx].ver, sizeof(s_fl[idx].ver), "%.23s", ver ? ver : "");
    nvs_handle_t h;
    if (nvs_open("radiofw", NVS_READWRITE, &h) != ESP_OK) { return; }
    char k[4] = {'f', 'l', (char)('1' + idx), 0}, v[40];
    snprintf(v, sizeof(v), "%s:%s", s_fl[idx].type, s_fl[idx].ver);
    nvs_set_str(h, k, v);
    nvs_commit(h);
    nvs_close(h);
}

static const char *fw_type_name(uint8_t t)
{
    static const char *const n[] = {"unknown", "coordinator", "router", "thread", "multipan", "bootloader"};
    return t < sizeof(n) / sizeof(n[0]) ? n[t] : "unknown";
}

// EFR32 series (PLAN 1.3): board "radio" field, then the EZSP MFG board / string tokens; NULL unknown
static const char *ri_series(const ri_t *t)
{
    const char *s = zb_radio_efr32_series(board_radio());
    if (!s && t->role == UART_ROLE_EZSP)
    {
        s = t->board[0] ? zb_radio_efr32_series(t->board) : NULL;
        if (!s && t->mfg[0]) { s = zb_radio_efr32_series(t->mfg); }
    }
    return s;
}

bool radio_info_lock(int wait_ms)
{
    return s_probe && xSemaphoreTake(s_probe, pdMS_TO_TICKS(wait_ms)) == pdTRUE;
}

void radio_info_unlock(void)
{
    if (s_probe) { xSemaphoreGive(s_probe); }
}

void radio_info_keep_chip(int idx, const char *chip)
{
    if (!idx_ok(idx) || !s_data || !chip || (strncmp(chip, "CC", 2) && strncmp(chip, "ESP32", 5))) { return; }
    xSemaphoreTake(s_data, portMAX_DELAY);
    ri_t *t = &s_ri[idx];
    if (!t->model[0])
    {
        snprintf(t->model, sizeof(t->model), "%s", chip);
        t->model_ts_ms = now_ms();
    }
    xSemaphoreGive(s_data);
    if (!strcmp(s_fl[idx].chip, chip)) { return; }
    snprintf(s_fl[idx].chip, sizeof(s_fl[idx].chip), "%.23s", chip);
    nvs_handle_t h;
    if (nvs_open("radiofw", NVS_READWRITE, &h) != ESP_OK) { return; }
    char k[4] = {'c', 'l', (char)('1' + idx), 0};
    nvs_set_str(h, k, s_fl[idx].chip);
    nvs_commit(h);
    nvs_close(h);
}

bool radio_info_chip(int idx, char *out, size_t size, int *baud)
{
    if (out && size) { out[0] = 0; }
    if (!idx_ok(idx) || !s_data || !out || !size)
    {
        return false;
    }
    xSemaphoreTake(s_data, portMAX_DELAY);
    ri_t t = s_ri[idx];
    xSemaphoreGive(s_data);
    const char *series = ri_series(&t);
    snprintf(out, size, "%s", series ? series : t.model);
    if (baud) { *baud = t.baud; }
    return out[0] != 0;
}

cJSON *radio_info_json(int idx, radio_op_t op)
{
    if (!idx_ok(idx))
    {
        return NULL;
    }
    const char *reason = NULL;
    if (!s_data)
    {
        reason = "off";
    }
    else if (op != RADIO_OP_CACHED)
    {
        reason = run_probe(idx, false, false, 1500, op == RADIO_OP_VERSION);
    }
    cJSON *o = cJSON_CreateObject();
    if (!o)
    {
        return NULL;
    }
    ri_t t = {0};
    if (s_data)
    {
        xSemaphoreTake(s_data, portMAX_DELAY);
        t = s_ri[idx];
        xSemaphoreGive(s_data);
    }
    if (!reason && op == RADIO_OP_CACHED)
    {
        reason = t.role == UART_ROLE_RAW ? "raw" : !uart_running(idx) ? "off" : t.valid ? NULL : (t.err ? t.err : "pending");
    }
    int64_t now = now_ms();
    cJSON_AddNumberToObject(o, "uart", idx + 1);
    cJSON_AddStringToObject(o, "role", role_name(t.role));
    cJSON_AddNumberToObject(o, "roleId", t.role);
    cJSON_AddBoolToObject(o, "ok", reason == NULL);
    if (reason) { cJSON_AddStringToObject(o, "reason", reason); }
    cJSON_AddBoolToObject(o, "busy", t.busy);
    cJSON_AddBoolToObject(o, "canBsl", zb_ctl_can_bsl(idx));
    cJSON_AddBoolToObject(o, "canReset", zb_ctl_can_reset(idx));
    cJSON_AddNumberToObject(o, "uptime", (double)now);
    const char *series = ri_series(&t);
    const char *fwt = t.fw_type ? fw_type_name(t.fw_type) : t.boot_only ? "bootloader"
                    : t.valid && t.role != UART_ROLE_RAW ? "coordinator" : "unknown";
    bool fl = !strcmp(fwt, "unknown") && s_fl[idx].type[0] && !t.busy; // nothing answered: what was flashed last
    cJSON_AddStringToObject(o, "fwType", fl ? s_fl[idx].type : fwt);
    cJSON_AddStringToObject(o, "fwVer", fl ? s_fl[idx].ver : t.fw_type ? t.fw_ver : t.fw);
    if (fl) { cJSON_AddStringToObject(o, "fwSrc", "flashed"); }
    cJSON_AddStringToObject(o, "series", series ? series : "");
    cJSON_AddStringToObject(o, "radio", board_radio());
    if (t.role == UART_ROLE_RAW)
    {
        if (t.model[0] || series) { cJSON_AddStringToObject(o, "model", series ? series : t.model); }
        if (t.fw_type) { cJSON_AddNumberToObject(o, "baud", t.baud); }
        return o; // raw: no coordinator identity
    }
    if (t.baud) { cJSON_AddNumberToObject(o, "baud", t.baud); } // baud the coordinator answered at
#if CONFIG_XZG_ZIGBEE
    // local mode: the coordinator owns the UART (no probe possible): show what the running stack reports
    if (!uart_running(idx) && zigbee_glue_line() == idx + 1)
    {
        cJSON *zs = t.valid ? NULL : xzg_zigbee_status_json(); // boot read failed: what the running stack reports
        const cJSON *zf = zs ? cJSON_GetObjectItem(zs, "fw") : NULL, *zi = zs ? cJSON_GetObjectItem(zs, "ieee") : NULL;
        if (t.valid)
        {
            cJSON_ReplaceItemInObject(o, "ok", cJSON_CreateBool(true));
            cJSON_DeleteItemFromObject(o, "reason");
        }
        else if (cJSON_IsString(zf) && zf->valuestring[0])
        {
            snprintf(t.fw, sizeof(t.fw), "%s", zf->valuestring);
            if (cJSON_IsString(zi) && strlen(zi->valuestring) == 16) // "80f1b2..." -> "80:F1:B2:..." as the probe shows it
            {
                uint8_t ie[8];
                for (int k = 0; k < 8; k++) { ie[7 - k] = (uint8_t)strtoul((char[3]){zi->valuestring[2 * k], zi->valuestring[2 * k + 1], 0}, NULL, 16); }
                zb_radio_ieee_str(ie, t.ieee, sizeof(t.ieee));
            }
            cJSON_ReplaceItemInObject(o, "ok", cJSON_CreateBool(true));
            cJSON_DeleteItemFromObject(o, "reason");
            t.valid = true;
            if (!t.fw_type) // fwType / fwVer above were built before the stack's answer was known
            {
                // the running stack answers: not the "as flashed" record (local mode right after a radio flash)
                const char *fv = !strncmp(t.fw, "ZBOSS ", 6) ? t.fw + 6 : t.fw; // "ZBOSS 1.5.0.83/3.15" as the probe shows it
                cJSON_ReplaceItemInObject(o, "fwType", cJSON_CreateString("coordinator"));
                cJSON_ReplaceItemInObject(o, "fwVer", cJSON_CreateString(fv));
                cJSON_DeleteItemFromObject(o, "fwSrc");
            }
            if (t.role == UART_ROLE_ZBOSS && !t.proto[0]) { snprintf(t.proto, sizeof(t.proto), "ZBOSS NCP"); }
            if (!t.baud) { t.baud = (int)zigbee_effective_baud(zigbee_adapter_for_role(t.role)); }
            const char *v = strstr(t.fw, "EZSP v"); // "EmberZNet 9.1.0.0 EZSP v19"
            if (v && !t.proto[0]) { snprintf(t.proto, sizeof(t.proto), "%s", v); }
            // keep it (re-read after a radio flash in local mode): "Updated" gets a time, later reads skip this path
            t.ts_ms = now;
            t.from_boot = false;
            xSemaphoreTake(s_data, portMAX_DELAY);
            ri_t *c = &s_ri[idx];
            if (!c->valid && !c->busy && c->role == t.role)
            {
                snprintf(c->fw, sizeof(c->fw), "%s", t.fw);
                snprintf(c->ieee, sizeof(c->ieee), "%s", t.ieee);
                snprintf(c->proto, sizeof(c->proto), "%s", t.proto);
                c->baud = t.baud;
                c->ts_ms = now;
                c->from_boot = false;
                c->valid = true;
            }
            xSemaphoreGive(s_data);
        }
        cJSON_AddBoolToObject(o, "local", true);
        cJSON_Delete(zs);
    }
#endif
    cJSON_AddBoolToObject(o, "valid", t.valid);
    cJSON_AddStringToObject(o, "type", t.role == UART_ROLE_ZSTACK ? "znp" : t.role == UART_ROLE_ZBOSS ? "zboss" : "ezsp");
    cJSON_AddStringToObject(o, "model", series ? series : t.model[0] ? t.model : "unknown"); // never the "EFR32MG<micro>" guess
    if (t.model_err[0]) { cJSON_AddStringToObject(o, "modelErr", t.model_err); }
    if (t.model_ts_ms) { cJSON_AddNumberToObject(o, "modelAge", (double)((now - t.model_ts_ms) / 1000)); }
    cJSON_AddStringToObject(o, "ieee", t.ieee);
    cJSON_AddStringToObject(o, "fw", t.fw);
    cJSON_AddStringToObject(o, "proto", t.proto);
    if (t.role == UART_ROLE_ZSTACK)
    {
        cJSON_AddNumberToObject(o, "fwRev", t.fw_rev);
        cJSON_AddNumberToObject(o, "product", t.product);
        cJSON_AddNumberToObject(o, "transport", t.transport);
        cJSON_AddNumberToObject(o, "cap", t.cap);
    }
    else
    {
        cJSON_AddNumberToObject(o, "stackType", t.product);
        cJSON_AddNumberToObject(o, "build", t.build);
        cJSON_AddStringToObject(o, "board", t.board);
        cJSON_AddStringToObject(o, "mfg", t.mfg);
        cJSON_AddStringToObject(o, "bootloader", t.bl);
        cJSON_AddBoolToObject(o, "bootOnly", t.boot_only);
        cJSON_AddNumberToObject(o, "baud", t.baud);
    }
    cJSON_AddNumberToObject(o, "rtt", t.rtt);
    cJSON_AddNumberToObject(o, "updated", (double)t.ts_ms);
    if (t.ts_ms) { cJSON_AddNumberToObject(o, "age", (double)((now - t.ts_ms) / 1000)); }
    cJSON_AddBoolToObject(o, "fromBoot", t.from_boot);
    return o;
}
