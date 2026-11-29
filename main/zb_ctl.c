#include "zb_ctl.h"
#include "board.h"
#include "uarts.h"
#include "soc/soc_caps.h"

#define BOOT_SEQ_MAX 12

typedef struct
{
    gpio_num_t pin;
    int level;
    int ms;
} boot_step_t;

static boot_step_t s_seq_reset[BOOT_SEQ_MAX], s_seq_bsl[BOOT_SEQ_MAX], s_seq_run[BOOT_SEQ_MAX],
    s_seq_rejoin[BOOT_SEQ_MAX];
static int s_n_reset, s_n_bsl, s_n_run, s_n_rejoin;
// Radio control lines per UART (idx 0 = uart1, 1 = uart2); level = shadow of the driven level.
typedef struct
{
    gpio_num_t pin;
    int level;
} zb_line_t;
static zb_line_t s_rst[ZB_CTL_UARTS] = {{GPIO_NUM_NC, 1}, {GPIO_NUM_NC, 1}};
static zb_line_t s_bsl[ZB_CTL_UARTS] = {{GPIO_NUM_NC, 1}, {GPIO_NUM_NC, 1}};

static void pin_out(gpio_num_t pin)
{
    if (pin == GPIO_NUM_NC || !GPIO_IS_VALID_OUTPUT_GPIO(pin))
    {
        return;
    }
    gpio_reset_pin(pin);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, 1);
}

static void pin_set(gpio_num_t pin, int level)
{
    if (pin != GPIO_NUM_NC && GPIO_IS_VALID_OUTPUT_GPIO(pin))
    {
        gpio_set_level(pin, level);
        for (int i = 0; i < ZB_CTL_UARTS; i++)
        {
            if (pin == s_rst[i].pin) { s_rst[i].level = level; }
            if (pin == s_bsl[i].pin) { s_bsl[i].level = level; }
        }
    }
}

// steps: [[pin, level, ms], ...]
static int seq_parse(const cJSON *steps, boot_step_t *out, int max)
{
    int n = 0;
    if (!cJSON_IsArray(steps))
    {
        return 0;
    }
    const cJSON *item;
    cJSON_ArrayForEach(item, steps)
    {
        if (!cJSON_IsArray(item) || cJSON_GetArraySize(item) < 3 || n >= max)
        {
            continue;
        }
        const cJSON *p = cJSON_GetArrayItem(item, 0);
        const cJSON *l = cJSON_GetArrayItem(item, 1);
        const cJSON *t = cJSON_GetArrayItem(item, 2);
        if (!cJSON_IsNumber(p) || !cJSON_IsNumber(l) || !cJSON_IsNumber(t))
        {
            continue;
        }
        gpio_num_t pin = (gpio_num_t)p->valueint;
        if (!GPIO_IS_VALID_OUTPUT_GPIO(pin))
        {
            ESP_LOGW("zb_ctl", "boot seq: pin %d not usable, step skipped", pin);
            continue;
        }
        out[n].pin = pin;
        out[n].level = l->valueint ? 1 : 0;
        out[n].ms = t->valueint > 0 ? t->valueint : 0;
        n++;
    }
    return n;
}

// Load per-board boot sequences from /fs_data/boards.json (board "boot": {reset, bsl, run, rejoin}).
static void seq_load(const ThisConfigStruct *hw)
{
    s_n_reset = s_n_bsl = s_n_run = s_n_rejoin = 0;
    cJSON *root = boards_load();
    if (!root)
    {
        return;
    }
    const cJSON *b = boards_find(root, hw->board);
    const cJSON *boot = b ? cJSON_GetObjectItem(b, "boot") : NULL;
    if (cJSON_IsObject(boot))
    {
        s_n_reset = seq_parse(cJSON_GetObjectItem(boot, "reset"), s_seq_reset, BOOT_SEQ_MAX);
        s_n_bsl = seq_parse(cJSON_GetObjectItem(boot, "bsl"), s_seq_bsl, BOOT_SEQ_MAX);
        s_n_run = seq_parse(cJSON_GetObjectItem(boot, "run"), s_seq_run, BOOT_SEQ_MAX);
        s_n_rejoin = seq_parse(cJSON_GetObjectItem(boot, "rejoin"), s_seq_rejoin, BOOT_SEQ_MAX);
    }
    cJSON_Delete(root);
    // make every pin used by a sequence a driven output (idle high)
    for (int i = 0; i < s_n_reset; i++) pin_out(s_seq_reset[i].pin);
    for (int i = 0; i < s_n_bsl; i++) pin_out(s_seq_bsl[i].pin);
    for (int i = 0; i < s_n_run; i++) pin_out(s_seq_run[i].pin);
    for (int i = 0; i < s_n_rejoin; i++) pin_out(s_seq_rejoin[i].pin);
    if (s_n_reset || s_n_bsl || s_n_run || s_n_rejoin)
    {
        ESP_LOGI("zb_ctl", "boot sequences for %s: reset %d, bsl %d, run %d, rejoin %d", hw->board,
                 s_n_reset, s_n_bsl, s_n_run, s_n_rejoin);
    }
}

static void seq_run(const boot_step_t *seq, int n)
{
    for (int i = 0; i < n; i++)
    {
        pin_set(seq[i].pin, seq[i].level);
        if (seq[i].ms > 0)
        {
            vTaskDelay(pdMS_TO_TICKS(seq[i].ms));
        }
    }
}

void zb_ctl_init(const ThisConfigStruct *hw)
{
    const UartConfig *u[ZB_CTL_UARTS] = {&hw->uart1, &hw->uart2};
    for (int i = 0; i < ZB_CTL_UARTS; i++)
    {
        if (i > 0 && (SOC_UART_HP_NUM <= 2 || u[i]->uartLink == OFF))
        {
            continue; // uart2 lines only when that bridge can run (same condition as its /mdns entry)
        }
        s_rst[i].pin = u[i]->rstPin;
        s_bsl[i].pin = u[i]->bslPin;
        pin_out(s_bsl[i].pin);
        pin_out(s_rst[i].pin);
    }
    seq_load(hw);
}

static bool idx_ok(int idx) { return idx >= 0 && idx < ZB_CTL_UARTS; }

// Per-board sequences belong to uart1 (the board's radio); uart2 always uses the legacy active-low pulses.
void zb_reset_idx(int idx)
{
    if (!idx_ok(idx)) { return; }
    ESP_LOGW("zb_ctl", "uart%d reset", idx + 1);
    uarts_exclusive(false);
    if (idx == 0 && s_n_reset)
    {
        seq_run(s_seq_reset, s_n_reset);
        return;
    }
    pin_set(s_rst[idx].pin, 0);
    vTaskDelay(pdMS_TO_TICKS(50));
    pin_set(s_rst[idx].pin, 1);
    vTaskDelay(pdMS_TO_TICKS(500));
}

void zb_enter_bsl_idx(int idx)
{
    if (!idx_ok(idx)) { return; }
    ESP_LOGW("zb_ctl", "uart%d enter BSL", idx + 1);
    if (idx == 0 && s_n_bsl)
    {
        seq_run(s_seq_bsl, s_n_bsl);
        return;
    }
    pin_set(s_rst[idx].pin, 0);
    pin_set(s_bsl[idx].pin, 0);
    vTaskDelay(pdMS_TO_TICKS(50));
    pin_set(s_rst[idx].pin, 1);
    vTaskDelay(pdMS_TO_TICKS(500));
    pin_set(s_bsl[idx].pin, 1);
    vTaskDelay(pdMS_TO_TICKS(500));
}

void zb_router_rejoin_idx(int idx)
{
    if (!idx_ok(idx)) { return; }
    ESP_LOGW("zb_ctl", "uart%d router rejoin", idx + 1);
    uarts_exclusive(false);
    if (idx == 0 && s_n_rejoin)
    {
        seq_run(s_seq_rejoin, s_n_rejoin);
        return;
    }
    pin_set(s_bsl[idx].pin, 0);
    vTaskDelay(pdMS_TO_TICKS(250));
    pin_set(s_bsl[idx].pin, 1);
    vTaskDelay(pdMS_TO_TICKS(500));
}

// Leave the bootloader: the board "run" sequence when defined (BSL released + reset), else a plain reset.
void zb_run_idx(int idx)
{
    if (!idx_ok(idx)) { return; }
    if (idx == 0 && s_n_run)
    {
        ESP_LOGW("zb_ctl", "uart1 run");
        seq_run(s_seq_run, s_n_run);
        return;
    }
    pin_set(s_bsl[idx].pin, 1);
    zb_reset_idx(idx);
}

bool zb_ctl_can_bsl(int idx)
{
    if (!idx_ok(idx)) { return false; }
    if (idx == 0 && s_n_bsl) { return true; }
    return s_rst[idx].pin != GPIO_NUM_NC && s_bsl[idx].pin != GPIO_NUM_NC;
}

bool zb_ctl_can_reset(int idx)
{
    if (!idx_ok(idx)) { return false; }
    return (idx == 0 && s_n_reset) || s_rst[idx].pin != GPIO_NUM_NC;
}

void zb_reset(void) { zb_reset_idx(0); }
void zb_enter_bsl(void) { zb_enter_bsl_idx(0); }
void zb_router_rejoin(void) { zb_router_rejoin_idx(0); }

// Active (asserted) level of a pin = level driven by the first step of `seq` touching it (default active low).
static int active_level(const boot_step_t *seq, int n, gpio_num_t pin)
{
    for (int i = 0; i < n; i++)
    {
        if (seq[i].pin == pin) { return seq[i].level; }
    }
    return 0;
}

void zb_ctl_pin_info(int idx, int *rst_pin, int *bsl_pin, int *rst_active, int *bsl_active)
{
    gpio_num_t r = idx_ok(idx) ? s_rst[idx].pin : GPIO_NUM_NC, b = idx_ok(idx) ? s_bsl[idx].pin : GPIO_NUM_NC;
    if (rst_pin) { *rst_pin = r == GPIO_NUM_NC ? -1 : r; }
    if (bsl_pin) { *bsl_pin = b == GPIO_NUM_NC ? -1 : b; }
    if (rst_active) { *rst_active = active_level(s_seq_reset, s_n_reset, r); }
    if (bsl_active) { *bsl_active = active_level(s_seq_bsl, s_n_bsl, b); }
}

void zb_ctl_set_lines(int idx, int has_rst, int rst_lvl, int has_bsl, int bsl_lvl)
{
    int rp = -1, bp = -1, ra = 0, ba = 0;
    zb_ctl_pin_info(idx, &rp, &bp, &ra, &ba);
    // BSL must be asserted BEFORE reset is released (the chip samples it at start-up); otherwise reset first.
    bool bsl_first = has_bsl && bsl_lvl && has_rst && !rst_lvl;
    for (int pass = 0; pass < 2; pass++)
    {
        bool do_bsl = (pass == 0) == bsl_first;
        if (do_bsl && has_bsl && bp >= 0) { pin_set((gpio_num_t)bp, bsl_lvl ? (ba ? 1 : 0) : (ba ? 0 : 1)); }
        if (!do_bsl && has_rst && rp >= 0) { pin_set((gpio_num_t)rp, rst_lvl ? (ra ? 1 : 0) : (ra ? 0 : 1)); }
    }
    int rl = 1, bl = 1;
    zb_ctl_level_info(idx, &rl, &bl);
    ESP_LOGI("zb_ctl", "uart%d lines rst=%c bsl=%c -> GPIO%d=%d GPIO%d=%d", idx + 1, has_rst ? '0' + rst_lvl : '-',
             has_bsl ? '0' + bsl_lvl : '-', rp, rl, bp, bl);
}

// Shadowed driven levels (gpio_get_level reads the input buffer, not the output).
void zb_ctl_level_info(int idx, int *rst_lvl, int *bsl_lvl)
{
    if (rst_lvl) { *rst_lvl = idx_ok(idx) ? s_rst[idx].level : 1; }
    if (bsl_lvl) { *bsl_lvl = idx_ok(idx) ? s_bsl[idx].level : 1; }
}
