#include "zb_ctl.h"

static gpio_num_t s_rst = GPIO_NUM_NC;
static gpio_num_t s_bsl = GPIO_NUM_NC;

static void pin_out(gpio_num_t pin)
{
    if (pin == GPIO_NUM_NC)
    {
        return;
    }
    gpio_reset_pin(pin);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, 1);
}

static void pin_set(gpio_num_t pin, int level)
{
    if (pin != GPIO_NUM_NC)
    {
        gpio_set_level(pin, level);
    }
}

void zb_ctl_init(const UartConfig *u)
{
    s_rst = u->rstPin;
    s_bsl = u->bslPin;
    pin_out(s_bsl);
    pin_out(s_rst);
}

void zb_reset(void)
{
    ESP_LOGW("zb_ctl", "reset");
    pin_set(s_rst, 0);
    vTaskDelay(pdMS_TO_TICKS(50));
    pin_set(s_rst, 1);
    vTaskDelay(pdMS_TO_TICKS(500));
}

void zb_enter_bsl(void)
{
    ESP_LOGW("zb_ctl", "enter BSL");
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
    pin_set(s_bsl, 0);
    vTaskDelay(pdMS_TO_TICKS(250));
    pin_set(s_bsl, 1);
    vTaskDelay(pdMS_TO_TICKS(500));
}
