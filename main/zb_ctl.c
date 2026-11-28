#include "zb_ctl.h"
#include "board.h"
#include "uarts.h"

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
static gpio_num_t s_rst = GPIO_NUM_NC;
static int s_rst_level = 1, s_bsl_level = 1; // shadow of driven levels
static gpio_num_t s_bsl = GPIO_NUM_NC;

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
        if (pin == s_rst) { s_rst_level = level; }
        if (pin == s_bsl) { s_bsl_level = level; }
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
    s_rst = hw->uart1.rstPin;
    s_bsl = hw->uart1.bslPin;
    pin_out(s_bsl);
    pin_out(s_rst);
    seq_load(hw);
}

void zb_reset(void)
{
    ESP_LOGW("zb_ctl", "reset");
    uarts_exclusive(false);
    if (s_n_reset)
    {
        seq_run(s_seq_reset, s_n_reset);
        return;
    }
    pin_set(s_rst, 0);
    vTaskDelay(pdMS_TO_TICKS(50));
    pin_set(s_rst, 1);
    vTaskDelay(pdMS_TO_TICKS(500));
}

void zb_enter_bsl(void)
{
    ESP_LOGW("zb_ctl", "enter BSL");
    if (s_n_bsl)
    {
        seq_run(s_seq_bsl, s_n_bsl);
        return;
    }
    pin_set(s_rst, 0);
    pin_set(s_bsl, 0);
    vTaskDelay(pdMS_TO_TICKS(50));
    pin_set(s_rst, 1);
    vTaskDelay(pdMS_TO_TICKS(500));
    pin_set(s_bsl, 1);
    vTaskDelay(pdMS_TO_TICKS(500));
}

void zb_router_rejoin(void)
{
    ESP_LOGW("zb_ctl", "router rejoin");
    uarts_exclusive(false);
    if (s_n_rejoin)
    {
        seq_run(s_seq_rejoin, s_n_rejoin);
        return;
    }
    pin_set(s_bsl, 0);
    vTaskDelay(pdMS_TO_TICKS(250));
    pin_set(s_bsl, 1);
    vTaskDelay(pdMS_TO_TICKS(500));
}

// Active (asserted) level per pin = level driven by the first boot-sequence step touching it.
void zb_ctl_pin_info(int *rst_pin, int *bsl_pin, int *rst_active, int *bsl_active)
{
    if (rst_pin) { *rst_pin = s_rst == GPIO_NUM_NC ? -1 : s_rst; }
    if (bsl_pin) { *bsl_pin = s_bsl == GPIO_NUM_NC ? -1 : s_bsl; }
    int ra = 0, ba = 0; // default: active low
    for (int i = 0; i < s_n_reset; i++)
    {
        if (s_seq_reset[i].pin == s_rst) { ra = s_seq_reset[i].level; break; }
    }
    for (int i = 0; i < s_n_bsl; i++)
    {
        if (s_seq_bsl[i].pin == s_bsl) { ba = s_seq_bsl[i].level; break; }
    }
    if (rst_active) { *rst_active = ra; }
    if (bsl_active) { *bsl_active = ba; }
}

void zb_ctl_set_lines(int has_rst, int rst_lvl, int has_bsl, int bsl_lvl)
{
    int rp = -1, bp = -1, ra = 0, ba = 0;
    zb_ctl_pin_info(&rp, &bp, &ra, &ba);
    // BSL must be asserted BEFORE reset is released (the chip samples it at start-up); otherwise reset first.
    bool bsl_first = has_bsl && bsl_lvl && has_rst && !rst_lvl;
    for (int pass = 0; pass < 2; pass++)
    {
        bool do_bsl = (pass == 0) == bsl_first;
        if (do_bsl && has_bsl && bp >= 0) { pin_set((gpio_num_t)bp, bsl_lvl ? (ba ? 1 : 0) : (ba ? 0 : 1)); }
        if (!do_bsl && has_rst && rp >= 0) { pin_set((gpio_num_t)rp, rst_lvl ? (ra ? 1 : 0) : (ra ? 0 : 1)); }
    }
    ESP_LOGI("zb_ctl", "lines rst=%c bsl=%c -> GPIO%d=%d GPIO%d=%d", has_rst ? '0' + rst_lvl : '-',
             has_bsl ? '0' + bsl_lvl : '-', rp, s_rst_level, bp, s_bsl_level);
}

// Shadowed driven levels (gpio_get_level reads the input buffer, not the output).
void zb_ctl_level_info(int *rst_lvl, int *bsl_lvl)
{
    if (rst_lvl) { *rst_lvl = s_rst_level; }
    if (bsl_lvl) { *bsl_lvl = s_bsl_level; }
}
