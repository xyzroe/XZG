#include <math.h>
#include "esp_system.h"
#include "chip.h"
#include "soc/soc_caps.h"
#include "sdkconfig.h"
#include "esp_timer.h"
#if CONFIG_SPIRAM
#include "esp_psram.h"
#include "esp_private/esp_gpio_reserve.h"
#endif
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if SOC_TEMP_SENSOR_SUPPORTED
#include "driver/temperature_sensor.h"
static temperature_sensor_handle_t s_tsens;
#elif CONFIG_IDF_TARGET_ESP32
// classic ESP32: coarse sensor in the SAR block, returns raw degrees F (128 = no data)
extern uint8_t temprature_sens_read(void) __attribute__((weak));
#endif

static const char *TAG __attribute__((unused)) = "chip";

void chip_init(void)
{
#if SOC_TEMP_SENSOR_SUPPORTED
    temperature_sensor_config_t cfg = TEMPERATURE_SENSOR_CONFIG_DEFAULT(10, 80);
    if (temperature_sensor_install(&cfg, &s_tsens) != ESP_OK || temperature_sensor_enable(s_tsens) != ESP_OK)
    {
        ESP_LOGW(TAG, "temperature sensor unavailable");
        s_tsens = NULL;
    }
#endif
}

const char *chip_family(void)
{
    static char name[16];
    if (!name[0])
    {
        // CONFIG_IDF_TARGET = "esp32s3" -> "ESP32-S3"
        const char *t = CONFIG_IDF_TARGET;
        size_t n = 0;
        for (const char *p = t; *p && n < sizeof(name) - 2; p++)
        {
            if (n == 5 && *p >= 'a' && *p <= 'z')
                name[n++] = '-';
            name[n++] = (*p >= 'a' && *p <= 'z') ? *p - 32 : *p;
        }
        name[n] = 0;
    }
    return name;
}

bool chip_temperature(float *c)
{
#if SOC_TEMP_SENSOR_SUPPORTED
    return s_tsens && temperature_sensor_get_celsius(s_tsens, c) == ESP_OK;
#elif CONFIG_IDF_TARGET_ESP32
    // legacy ROM sensor: 128 / 0 = not ready (often right after reset or radio activity); retry, then keep the last good value
    static float last = NAN;
    if (!temprature_sens_read)
        return false;
    for (int i = 0; i < 5; i++)
    {
        uint8_t raw = temprature_sens_read();
        if (raw != 128 && raw != 0)
        {
            last = ((float)raw - 32.0f) / 1.8f;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    if (isnan(last))
        return false;
    *c = last;
    return true;
#else
    return false;
#endif
}

// Pins outside the flash range that carry the PSRAM: ESP32 with PSRAM on GPIO16 (CS; ESP32-D0WDR2 has it inside the package)
// and GPIO17 (CLK, WROVER modules), ESP32-S3 with octal PSRAM. The PSRAM driver reserves its pins, but also when it finds
// no PSRAM. Read once at the start (app_main): later other drivers reserve and release pins, too.
bool chip_psram_pin(int gpio)
{
#if CONFIG_SPIRAM
    static uint64_t mask;
    static bool known;
    if (!known)
    {
        known = true;
#if CONFIG_IDF_TARGET_ESP32
        static const int8_t cand[] = {16, 17};
#else
        static const int8_t cand[] = {33, 34, 35, 36, 37};
#endif
        for (size_t i = 0; esp_psram_is_initialized() && i < sizeof(cand); i++)
            if (esp_gpio_is_reserved(1ULL << cand[i]))
                mask |= 1ULL << cand[i];
    }
    return gpio >= 0 && gpio < 64 && (mask >> gpio & 1);
#else
    return false;
#endif
}

// GPIOs that are not usable for user peripherals (SPI flash / PSRAM)
static bool gpio_reserved(int n)
{
    if (chip_psram_pin(n))
        return true;
#if CONFIG_IDF_TARGET_ESP32
    return n >= 6 && n <= 11;
#elif CONFIG_IDF_TARGET_ESP32S2 || CONFIG_IDF_TARGET_ESP32S3
    return n >= 26 && n <= 32;
#elif CONFIG_IDF_TARGET_ESP32C3
    return n >= 12 && n <= 17;
#elif CONFIG_IDF_TARGET_ESP32C6
    return n >= 24 && n <= 30;
#else
    return false;
#endif
}

const char *chip_pin_problem(int n, bool out, bool *fatal)
{
    *fatal = false;
    if (n < 0 || n >= GPIO_NUM_MAX || !GPIO_IS_VALID_GPIO(n))
        return "does not exist on this chip";
    if ((*fatal = gpio_reserved(n)))
        return chip_psram_pin(n) ? "is used by the PSRAM of this chip" : "is used by the flash of this chip";
    return out && !GPIO_IS_VALID_OUTPUT_GPIO(n) ? "is input-only" : NULL;
}

cJSON *chip_info_json(void)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "family", chip_family());
    cJSON_AddStringToObject(o, "model", get_chip_model());
    cJSON_AddStringToObject(o, "target", CONFIG_IDF_TARGET);
    #if SOC_EMAC_SUPPORTED
    cJSON_AddBoolToObject(o, "emac", true);
#else
    cJSON_AddBoolToObject(o, "emac", false); /* SOC_EMAC_SUPPORTED is undefined on chips without EMAC */
#endif
    cJSON_AddBoolToObject(o, "wifi", SOC_WIFI_SUPPORTED);
    cJSON_AddNumberToObject(o, "uarts", SOC_UART_HP_NUM);
    float t;
    cJSON_AddBoolToObject(o, "temp", chip_temperature(&t));
    cJSON *g = cJSON_AddArrayToObject(o, "gpios");
    cJSON *in = cJSON_AddArrayToObject(o, "inputOnly");
    for (int i = 0; i < GPIO_NUM_MAX; i++)
    {
        if (!GPIO_IS_VALID_GPIO(i) || gpio_reserved(i))
            continue;
        cJSON_AddItemToArray(g, cJSON_CreateNumber(i));
        if (!GPIO_IS_VALID_OUTPUT_GPIO(i))
            cJSON_AddItemToArray(in, cJSON_CreateNumber(i));
    }
    return o;
}

// CPU load = share of wall time NOT spent in the idle tasks (ISR time counts as busy). The run-time counter
// is read per core and summed, so the window is normalised by the core count. Cached for 1 s: any number of
// SSE clients / page loads can call this.
int chip_cpu_load(void)
{
    static configRUN_TIME_COUNTER_TYPE last_idle;
    static int64_t last_us;
    static int load;
    int64_t now = esp_timer_get_time();
    if (now - last_us >= 1000000)
    {
        configRUN_TIME_COUNTER_TYPE idle = 0;
        for (int c = 0; c < portNUM_PROCESSORS; c++)
        {
            idle += ulTaskGetIdleRunTimeCounterForCore(c);
        }
        if (last_us)
        {
            int idle_pct = (int)((int64_t)(configRUN_TIME_COUNTER_TYPE)(idle - last_idle) * 100 / ((now - last_us) * portNUM_PROCESSORS));
            load = idle_pct > 100 ? 0 : 100 - idle_pct;
        }
        last_idle = idle;
        last_us = now;
    }
    return load;
}

const char *chip_idf_info(void)
{
    static char buf[48];
    if (!buf[0])
    {
#ifdef XZG_IDF_REV
        const char *rev = XZG_IDF_REV;
#else
        const char *rev = "";
#endif
        snprintf(buf, sizeof(buf), "%s%s%s%s", esp_get_idf_version(), rev[0] ? " (" : "", rev, rev[0] ? ")" : "");
    }
    return buf;
}

const char *chip_gcc_version(void) { return __VERSION__; }
