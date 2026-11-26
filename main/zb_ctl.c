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
