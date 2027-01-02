#include "per.h"
#include "board.h"
extern ThisConfigStruct hwConfig;
#include "zb_ctl.h"
#include "events.h"
#include "timesync.h"
#include "radio_flash.h"
#include "fwupdate.h"
#include "zigbee_glue.h"
#include "utils/led_logic.h"
#include <string.h>

extern SysVarsStruct vars;
extern SystemConfigStruct systemCfg;

#define TAG "per"
#define LED_TICK_MS 20
#define LED_SLOW_TICKS 10      // the polled event sources: about every 200 ms
#define LED_FIND_MS 10000
#define LED_MANUAL_NONE 0xff

// LED engine (#420, docs/HW_SETTINGS_DESIGN.md section 4): the event table (main/utils/led_logic.h) gives the
// mode of each LED; above it, strongest first: Find device -> night / click-off -> disable switch -> identify -> manual.
typedef struct
{
    gpio_num_t pin;
    uint8_t plr;      // level for "on"
    bool cfg_off;     // disable switch
    bool on;          // driven state
    uint8_t manual;   // LEDMode set by cmd=6 / MQTT, LED_MANUAL_NONE = table
    int8_t ev;        // winning event of the table, -1 = none
    uint32_t t0;      // ms at the start of the current pattern
    uint32_t id_t0;   // identify start
    uint16_t id_ms;   // identify length, 0 = none
} led_t;

static led_t s_led[LED_NUM]; // POWER_LED (1, green), MODE_LED (2, blue), LED_3 (3, red)
static uint8_t s_rows[LED_EV_COUNT];
static bool s_rgb;
static MistConfig s_m;
static bool s_click_off;
static bool s_night;
static volatile int s_clients;
static volatile uint8_t s_btn;   // 0, 3 or 5: button held that long
static volatile bool s_usb;      // a UART in USB mode (read at start and after a button release)
static volatile uint8_t s_reset; // bit 0: client count changed, bit 1: button released
static uint32_t s_find_t0;
static bool s_find;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

bool per_night_active(void) { return s_night; }
bool per_led_on(LED_t l) { return l >= POWER_LED && l <= LED_3 && s_led[l].pin != GPIO_NUM_NC && s_led[l].on; }
bool per_led_rgb(void) { return s_rgb; }

void per_led_set(LED_t which, LEDMode mode)
{
    if (which < POWER_LED || which > LED_3 || (s_rgb && which != POWER_LED))
        return; // RGB: LED 1 stands for the whole lamp
    led_t *l = &s_led[which];
    portENTER_CRITICAL(&s_mux);
    uint32_t now = now_ms();
    if (mode == LED_BLINK_5T || mode == LED_BLINK_1T)
    {
        l->id_t0 = now;
        l->id_ms = mode == LED_BLINK_5T ? 5000 : 1000;
    }
    else
    {
        if (mode == LED_TOGGLE)
            mode = l->on ? LED_OFF : LED_ON;
        l->manual = (uint8_t)mode;
        l->t0 = now;
    }
    portEXIT_CRITICAL(&s_mux);
}

void per_led_find(void)
{
    portENTER_CRITICAL(&s_mux);
    s_find_t0 = now_ms();
    s_find = true;
    portEXIT_CRITICAL(&s_mux);
}

void per_led_table(uint8_t rows[LED_EV_COUNT])
{
    portENTER_CRITICAL(&s_mux);
    memcpy(rows, s_rows, LED_EV_COUNT);
    portEXIT_CRITICAL(&s_mux);
}

void per_led_table_set(const uint8_t rows[LED_EV_COUNT])
{
    portENTER_CRITICAL(&s_mux);
    memcpy(s_rows, rows, LED_EV_COUNT);
    portEXIT_CRITICAL(&s_mux);
}

uint32_t per_led_events(void)
{
    uint32_t m = (1u << LED_EV_COUNT) - 1;
    if (!vars.hwBtnIs)
        m &= ~(1u << LED_EV_BTN3 | 1u << LED_EV_BTN5);
#if !CONFIG_XZG_ZIGBEE
    m &= ~(1u << LED_EV_PAIRING);
#endif
    return m;
}

void per_led_load(void)
{
    uint8_t rows[LED_EV_COUNT];
    bool rgb = s_rgb;
    led_cfg_res_t r = led_cfg_decode(ledCfg.len ? ledCfg.buf : NULL, ledCfg.len, rgb, rows);
    if (r == LED_CFG_BAD && ledCfg.len)
        ESP_LOGW(TAG, "ledCfg damaged: defaults used (the stored table is kept until a save)");
    per_led_table_set(rows);
}

void per_apply_config(void)
{
    s_led[POWER_LED].cfg_off = systemCfg.disableLedPwr;
    s_led[MODE_LED].cfg_off = systemCfg.disableLedUSB;
    s_led[LED_3].cfg_off = systemCfg.disableLed3;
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
    if ((s_clients > 0) != (n > 0) || s_clients != n)
        s_reset |= 1;
    s_clients = n;
}

// Polled sources: plain reads only (no lock, no JSON)
static uint32_t slow_events(void)
{
    uint32_t a = 0;
    if (radio_flash_busy(-1) || fwu_downloading())
        a |= 1u << LED_EV_FLASH;
    if (!vars.connectedEther && !vars.connectedWifi)
        a |= 1u << LED_EV_NONET;
    if (vars.apStarted)
        a |= 1u << LED_EV_AP;
#if CONFIG_XZG_ZIGBEE
    if (zigbee_pairing_open())
        a |= 1u << LED_EV_PAIRING;
#endif
    if (vars.mqttConn)
        a |= 1u << LED_EV_MQTT;
    if (vars.vpnWgConnect)
        a |= 1u << LED_EV_VPN;
    return a;
}

static void led_task(void *arg)
{
    uint32_t slow = 0;
    uint8_t rows[LED_EV_COUNT];
    led_state_t st;
    for (unsigned tick = 0;; tick++)
    {
        if (tick % LED_SLOW_TICKS == 0)
            slow = slow_events();
        uint32_t active = slow | 1u << LED_EV_POWER;
        if (s_clients > 0)
            active |= 1u << LED_EV_CLIENT;
        if (s_usb)
            active |= 1u << LED_EV_USB;
        if (s_btn == 3)
            active |= 1u << LED_EV_BTN3;
        else if (s_btn == 5)
            active |= 1u << LED_EV_BTN5;

        portENTER_CRITICAL(&s_mux);
        memcpy(rows, s_rows, LED_EV_COUNT);
        uint8_t reset = s_reset;
        s_reset = 0;
        portEXIT_CRITICAL(&s_mux);
        led_resolve(rows, active, s_rgb, &st);

        uint32_t now = now_ms();
        portENTER_CRITICAL(&s_mux);
        if (s_find && now - s_find_t0 >= LED_FIND_MS)
            s_find = false;
        bool find = s_find;
        uint32_t find_t0 = s_find_t0;
        for (int i = 0; i < LED_NUM; i++)
        {
            led_t *l = &s_led[i];
            uint8_t bit = 1u << i;
            // rule 6: a manual mode ends when the winner changes, on client changes / button release for LEDs in those rows
            bool end = st.ev[i] != l->ev ||
                       ((reset & 1) && (led_row_leds(rows[LED_EV_CLIENT]) & bit)) ||
                       ((reset & 2) && (led_row_leds(rows[LED_EV_BTN3] | rows[LED_EV_BTN5]) & bit));
            if (st.ev[i] != l->ev)
                l->t0 = now; // rule 4: the pattern starts again
            l->ev = st.ev[i];
            if (end && !(s_rgb && i != POWER_LED))
                s_led[s_rgb ? POWER_LED : i].manual = LED_MANUAL_NONE;
            if (l->id_ms && now - l->id_t0 >= l->id_ms)
                l->id_ms = 0;
        }
        for (int i = 0; i < LED_NUM; i++)
        {
            led_t *l = &s_led[i];
            if (l->pin == GPIO_NUM_NC)
                continue;
            const led_t *c = s_rgb ? &s_led[POWER_LED] : l; // RGB: LED 1 holds the switches of the lamp
            bool on;
            if (find)
                on = ((now - find_t0) % 1000) < 500;
            else if (s_click_off || s_night || c->cfg_off)
                on = false;
            else if (c->id_ms)
                on = ((now - c->id_t0) % 1000) < 500;
            else if (c->manual != LED_MANUAL_NONE)
                on = led_level((LEDMode)c->manual, now - c->t0);
            else
                on = led_level(st.mode[i], now - (s_rgb ? s_led[POWER_LED].t0 : l->t0));
            l->on = on;
        }
        portEXIT_CRITICAL(&s_mux);
        for (int i = 0; i < LED_NUM; i++)
            if (s_led[i].pin != GPIO_NUM_NC)
                gpio_set_level(s_led[i].pin, s_led[i].on ? s_led[i].plr : !s_led[i].plr);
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
                s_btn = 5;
                zb_enter_bsl();
            }
            else if (held >= 3000 && !bsl_done)
            {
                s_btn = 3;
            }
            vTaskDelay(pdMS_TO_TICKS(30));
        }
        uint32_t held = now_ms() - t0;
        switch (bsl_done ? BTN_NONE : btn_classify_release(held))
        {
        case BTN_CLICK:
            s_click_off = !s_click_off;
            ESP_LOGW(TAG, "button click: LEDs %s", s_click_off ? "off" : "on");
            events_send("leds", s_click_off ? "0" : "1");
            break;
        case BTN_HOLD3:
            usb_mode_toggle();
            break;
        default:
            break;
        }
        s_btn = 0;
        s_usb = board_uart_with_mode(&hwConfig, PORT_MODE_USB);
        s_reset |= 2;
    }
}

void per_start(const MistConfig *m)
{
    s_m = *m;
    s_rgb = m->ledRgb;
    s_led[POWER_LED] = (led_t){.pin = m->ledPwrPin, .plr = m->ledPwrPlr ? 1 : 0};
    s_led[MODE_LED] = (led_t){.pin = m->ledModePin, .plr = m->ledModePlr ? 1 : 0};
    s_led[LED_3] = (led_t){.pin = m->led3Pin, .plr = m->led3Plr ? 1 : 0};
    for (int i = 0; i < LED_NUM; i++)
    {
        s_led[i].manual = LED_MANUAL_NONE;
        s_led[i].ev = -1;
    }
    per_apply_config();
    per_led_load();
    s_usb = board_uart_with_mode(&hwConfig, PORT_MODE_USB);

    for (int i = 0; i < LED_NUM; i++)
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
    vars.hwLed3Is = s_led[LED_3].pin != GPIO_NUM_NC;
    vars.hwBtnIs = m->btnPin != GPIO_NUM_NC;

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
    if (vars.hwLedPwrIs || vars.hwLedUsbIs || vars.hwLed3Is)
        xTaskCreate(led_task, "leds", 3072, NULL, 4, NULL);
    ESP_LOGI(TAG, "button %d, LED 1 %d, LED 2 %d, LED 3 %d%s", m->btnPin, m->ledPwrPin, m->ledModePin, m->led3Pin, s_rgb ? " (RGB)" : "");
}
