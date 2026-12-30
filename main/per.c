#include "per.h"
#include "board.h"
extern ThisConfigStruct hwConfig;
#include "zb_ctl.h"
#include "events.h"
#include "timesync.h"
#include "automation_hooks.h"

extern SysVarsStruct vars;
extern SystemConfigStruct systemCfg;

#define TAG "per"
#define LED_TICK_MS 20

typedef struct
{
    gpio_num_t pin;
    uint8_t plr; // level for "on"
    LEDMode mode;
    LEDMode prev;
    uint32_t t0; // ms at mode start
    bool cfg_off;
    bool on; // driven state
} led_t;

static led_t s_led[2]; // POWER_LED, MODE_LED
static MistConfig s_m;
static bool s_click_off;
static bool s_night;
static int s_clients;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static bool per_leds_enabled(void) { return !s_click_off && !s_night; }
bool per_night_active(void) { return s_night; }
bool per_led_on(LED_t l) { return (l == POWER_LED || l == MODE_LED) && s_led[l].pin != GPIO_NUM_NC && s_led[l].on; }

void per_led_set(LED_t which, LEDMode mode)
{
    if (which != POWER_LED && which != MODE_LED)
        return;
    led_t *l = &s_led[which];
    portENTER_CRITICAL(&s_mux);
    if (mode == LED_TOGGLE)
        mode = (l->mode == LED_ON) ? LED_OFF : LED_ON;
    if (mode != LED_BLINK_5T && mode != LED_BLINK_1T)
        l->prev = mode;
    l->mode = mode;
    l->t0 = now_ms();
    portEXIT_CRITICAL(&s_mux);
}

int per_led_user(uint8_t which, uint8_t on)
{
    int r = -1;
    for (int i = 0; i < 2; i++)
    {
        led_t *l = &s_led[i];
        if ((which && which - 1 != i) || l->pin == GPIO_NUM_NC)
            continue;
        bool want = on == 2 ? (l->cfg_off || s_click_off) : on != 0;
        if (want && s_click_off) // the click switched all off: keep the other LED off
        {
            s_click_off = false;
            s_led[!i].cfg_off = true;
        }
        l->cfg_off = !want;
        r = 0;
    }
    return r;
}

void per_apply_config(void)
{
    s_led[POWER_LED].cfg_off = systemCfg.disableLedPwr;
    s_led[MODE_LED].cfg_off = systemCfg.disableLedUSB;
}

void per_night(bool active)
{
    if (s_night != active)
    {
        s_night = active;
        ESP_LOGW(TAG, "night mode %s", active ? "ON (LEDs off)" : "OFF");
        events_send("night", active ? "1" : "0");
    }
}

void per_socket_clients(int n)
{
    s_clients = n;
    if (s_led[POWER_LED].pin != GPIO_NUM_NC)
        per_led_set(POWER_LED, n > 0 ? LED_ON : LED_BLINK_1Hz);
}

static void led_task(void *arg)
{
    for (;;)
    {
        uint32_t now = now_ms();
        for (int i = 0; i < 2; i++)
        {
            led_t *l = &s_led[i];
            if (l->pin == GPIO_NUM_NC)
                continue;
            bool on = false;
            if (!l->cfg_off && per_leds_enabled())
            {
                uint32_t t = now - l->t0;
                if (l->mode == LED_BLINK_5T || l->mode == LED_BLINK_1T)
                {
                    uint32_t n = l->mode == LED_BLINK_5T ? 5 : 1;
                    if (t >= n * 1000)
                    {
                        per_led_set(i, l->prev);
                    }
                    on = (t % 1000) < 500;
                }
                else
                {
                    on = led_level(l->mode, t);
                }
            }
            l->on = on;
            gpio_set_level(l->pin, on ? l->plr : !l->plr);
        }
        vTaskDelay(pdMS_TO_TICKS(LED_TICK_MS));
    }
}

static bool pressed(void) { return gpio_get_level(s_m.btnPin) != (int)s_m.btnPlr; }

static void usb_mode_toggle(void)
{
    UartConfig *u = &hwConfig.uart1; // the button toggles USB on UART1 (a local coordinator there stays)
    if (uart_mode(u) == PORT_MODE_LOCAL || !uart_cfg_on(u))
    {
        ESP_LOGW(TAG, "UART1 is local Zigbee / not configured: mode kept");
        return;
    }
    u->mode = u->mode == PORT_MODE_USB ? PORT_MODE_NET : PORT_MODE_USB;
    if (hwConfig.uart2.mode == PORT_MODE_USB)
        hwConfig.uart2.mode = PORT_MODE_NET;
    saveHwConfig(&hwConfig);
    ESP_LOGW(TAG, "UART1 mode -> %s, restart", u->mode == PORT_MODE_USB ? "USB" : "network");
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
}

// after a click: 1 = a second click followed within 400 ms, 0 = none, -1 = another press (consumed)
static int btn_second_click(void)
{
    uint32_t t0 = now_ms();
    while (now_ms() - t0 < 400)
    {
        if (pressed())
        {
            uint32_t p = now_ms();
            while (pressed() && now_ms() - p < 1000)
                vTaskDelay(pdMS_TO_TICKS(20));
            return btn_classify_release(now_ms() - p) == BTN_CLICK ? 1 : -1;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return 0;
}

static void btn_leds_toggle(void)
{
    if (!s_m.btnClickLeds)
        return;
    s_click_off = !s_click_off;
    ESP_LOGW(TAG, "button click: LEDs %s", s_click_off ? "off" : "on");
    events_send("leds", s_click_off ? "0" : "1");
}

static void btn_task(void *arg)
{
    for (;;)
    {
        if (!pressed())
        {
            vTaskDelay(pdMS_TO_TICKS(30));
            continue;
        }
        uint32_t t0 = now_ms();
        bool bsl_done = false;
        while (pressed())
        {
            uint32_t held = now_ms() - t0;
            if (held >= 5000 && !bsl_done)
            {
                bsl_done = true;
                ESP_LOGW(TAG, "button 5 s: Zigbee BSL");
                per_led_set(MODE_LED, LED_FLASH_3Hz);
                zb_enter_bsl();
            }
            else if (held >= 3000 && !bsl_done)
            {
                per_led_set(MODE_LED, LED_FLASH_1Hz);
            }
            vTaskDelay(pdMS_TO_TICKS(30));
        }
        uint32_t held = now_ms() - t0;
        switch (bsl_done ? BTN_NONE : btn_classify_release(held))
        {
        case BTN_CLICK:
        {
            int d = au_glue_wants_double() ? btn_second_click() : 0;
            if (d == 1)
                au_glue_button("double");
            else if (d == 0)
            {
                btn_leds_toggle();
                au_glue_button("click");
            }
            break;
        }
        case BTN_LONG:
            btn_leds_toggle();
            au_glue_button("long");
            break;
        case BTN_HOLD3:
            usb_mode_toggle();
            break;
        default:
            break;
        }
        per_led_set(MODE_LED, board_uart_with_mode(&hwConfig, PORT_MODE_USB) ? LED_ON : LED_OFF);
    }
}

void per_start(const MistConfig *m)
{
    s_m = *m;
    s_led[POWER_LED] = (led_t){.pin = m->ledPwrPin, .plr = m->ledPwrPlr ? 1 : 0};
    s_led[MODE_LED] = (led_t){.pin = m->ledModePin, .plr = m->ledModePlr ? 1 : 0};
    per_apply_config();

    for (int i = 0; i < 2; i++)
    {
        if (s_led[i].pin != GPIO_NUM_NC)
        {
            gpio_reset_pin(s_led[i].pin);
            gpio_set_direction(s_led[i].pin, GPIO_MODE_OUTPUT);
            gpio_set_level(s_led[i].pin, !s_led[i].plr);
        }
    }
    vars.hwLedPwrIs = s_led[POWER_LED].pin != GPIO_NUM_NC;
    vars.hwLedUsbIs = s_led[MODE_LED].pin != GPIO_NUM_NC;
    vars.hwBtnIs = m->btnPin != GPIO_NUM_NC;

    if (vars.hwLedPwrIs)
        per_led_set(POWER_LED, s_clients > 0 ? LED_ON : LED_BLINK_1Hz);
    if (vars.hwLedUsbIs)
        per_led_set(MODE_LED, board_uart_with_mode(&hwConfig, PORT_MODE_USB) ? LED_ON : LED_OFF);

    if (vars.hwBtnIs)
    {
        gpio_reset_pin(m->btnPin);
        gpio_set_direction(m->btnPin, GPIO_MODE_INPUT);
        gpio_set_pull_mode(m->btnPin, m->btnPlr ? GPIO_PULLUP_ONLY : GPIO_PULLDOWN_ONLY); // idle level (input-only pins ignore this)
        // boot-time hold -> factory reset
        if (pressed())
        {
            ESP_LOGW(TAG, "button held at boot, hold 2 s for factory reset");
            uint32_t t0 = now_ms();
            while (pressed())
            {
                if (now_ms() - t0 >= 2000)
                {
                    ESP_LOGW(TAG, "FACTORY RESET");
                    nvs_flash_erase();
                    esp_restart();
                }
                vTaskDelay(pdMS_TO_TICKS(50));
            }
        }
        xTaskCreate(btn_task, "btn", 3072, NULL, 4, NULL);
    }
    if (vars.hwLedPwrIs || vars.hwLedUsbIs)
        xTaskCreate(led_task, "leds", 3072, NULL, 4, NULL);
    ESP_LOGI(TAG, "button %d, LED power %d, LED mode %d", m->btnPin, m->ledPwrPin, m->ledModePin);
}
