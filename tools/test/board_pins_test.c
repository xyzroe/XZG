// Host test of main/pins.c, built and run by tools/test/board_pins_test.sh once per chip
#undef NDEBUG
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "cJSON.h"

#define CONFIG_H
#define CHIP_H
typedef int gpio_num_t;
#define GPIO_NUM_NC (-1)
#include "types.inc"

// The chip (main/chip.c): valid, input-only and flash pins, PSRAM pins of a WROVER / octal module when psram is set
static bool psram;
static bool in(int n, int lo, int hi) { return n >= lo && n <= hi; }
#ifdef TEST_ESP32
#define SOC_EMAC_SUPPORTED 1
#define CHIP "esp32"
static bool valid(int n) { return in(n, 0, 39) && n != 24 && !in(n, 28, 31); }
static bool output(int n) { return n < 34; }
static bool flash(int n) { return in(n, 6, 11); }
static bool ram(int n) { return psram && in(n, 16, 17); }
#else
#define CHIP "esp32s3"
static bool valid(int n) { return in(n, 0, 48) && !in(n, 22, 25); }
static bool output(int n) { return n >= 0; }
static bool flash(int n) { return in(n, 26, 32); }
static bool ram(int n) { return psram && in(n, 33, 37); }
#endif
static const char *chip_pin_problem(int n, bool out, bool *fatal)
{
    *fatal = false;
    if (!valid(n)) return "does not exist on this chip";
    if ((*fatal = ram(n))) return "is used by the PSRAM of this chip";
    if ((*fatal = flash(n))) return "is used by the flash of this chip";
    return out && !output(n) ? "is input-only" : NULL;
}

#include "../../main/pins.c"
#if !defined(__APPLE__) && !(defined(__GLIBC__) && (__GLIBC__ > 2 || __GLIBC_MINOR__ >= 38))
static size_t strlcpy(char *d, const char *s, size_t n) { return snprintf(d, n, "%s", s); }
#endif
void board_cfg_from_json(ThisConfigStruct *cfg, const cJSON *obj);
#include "board.inc"

static ThisConfigStruct empty(void) { ThisConfigStruct c; board_cfg_defaults(&c); return c; }

static bool says(const char *got, const char *want)
{
    if (got && want ? !strcmp(got, want) : got == want) return true;
    printf("got  \"%s\"\nwant \"%s\"\n", got ? got : "(ok)", want ? want : "(ok)");
    return false;
}

static gpio_num_t *pin(ThisConfigStruct *c, const char *id)
{
    gpio_num_t *p;
    const char *k;
    for (int i = 0; (k = pins_form_field(c, i, &p)); i++)
        if (!strcmp(k, id)) return p;
    printf("no pin %s\n", id);
    abort();
}

// Each pin of the table: starts unset, survives the stored JSON, has its own form id, and clashes with each other pin
static void test_table(void)
{
    ThisConfigStruct c = empty(), d;
    gpio_num_t *p, *q;
    const char *a, *b;
    int n = 0;
    assert(says(pins_check(&c, NULL), NULL));
    for (int i = 0; (a = pins_form_field(&c, i, &p)); i++, n++)
    {
        assert(*p == GPIO_NUM_NC && a[0]);
        const uint8_t g = s_pins[i + N_FIXED].grp;
        c = empty();
        c.eth.phyType = g == ETH_SPI ? ETH_PHY_W5500 : g == ETH_EMAC ? ETH_PHY_LAN8720 : ETH_PHY_W5500;
        *p = 4;
        cJSON *j = cJSON_CreateObject();
        board_cfg_to_json(&c, j);
        d = empty();
        board_cfg_from_json(&d, j);
        cJSON_Delete(j);
        assert(*pin(&d, a) == 4);
        assert(says(pins_check(&c, NULL), NULL));
        for (int k = 0; (b = pins_form_field(&c, k, &q)); k++)
        {
            if (k == i) continue;
            assert(strcmp(a, b));
            const uint8_t h = s_pins[k + N_FIXED].grp;
            if ((g == ETH_SPI && h == ETH_EMAC) || (g == ETH_EMAC && h == ETH_SPI)) continue; // never both in use
            c.eth.phyType = g == ETH_EMAC || h == ETH_EMAC ? ETH_PHY_LAN8720 : ETH_PHY_W5500;
            *q = 4;
            const char *t = pins_check(&c, NULL);
            if (!t || !strstr(t, "GPIO 4 is used by")) { printf("no clash: %s - %s\n", a, b); abort(); }
            *q = GPIO_NUM_NC;
        }
        c = empty();
    }
    assert(n == N_PINS - N_FIXED && n >= 25);
}

static void test_boards(const char *file)
{
    FILE *f = fopen(file, "r");
    assert(f);
    static char txt[65536];
    txt[fread(txt, 1, sizeof(txt) - 1, f)] = 0;
    fclose(f);
    cJSON *root = cJSON_Parse(txt);
    const cJSON *b;
    int n = 0;
    cJSON_ArrayForEach(b, cJSON_GetObjectItem(root, "boards"))
    {
        const cJSON *chip = cJSON_GetObjectItem(b, "chip");
        if (strcmp(cJSON_IsString(chip) ? chip->valuestring : "esp32", CHIP)) continue;
        ThisConfigStruct c = empty(), e = empty();
        board_cfg_from_json(&c, b);
        printf("  %s\n", c.board);
        assert(says(pins_check(&c, &e), NULL) && says(pins_fatal(&c), NULL)); // can be saved on a new device
        n++;
    }
    cJSON_Delete(root);
    assert(n);
}

static void test_check(void)
{
    ThisConfigStruct c = empty(), old;
    c.uart1.txPin = 12;
    c.eth.phyType = ETH_PHY_W5500;
    c.eth.pwrPin = 12;
    assert(says(pins_check(&c, NULL), "UART1 TX: GPIO 12 is used by Ethernet PHY power/reset"));
    // all clashes are told, also between two misc pins and for a third user of the same GPIO
    c.mist.btnPin = c.mist.ledPwrPin = 5;
    c.uart2.ctsPin = 12;
    assert(says(pins_check(&c, NULL), "LED 1: GPIO 5 is used by button; UART1 TX: GPIO 12 is used by Ethernet PHY power/reset; "
                                      "UART2 CTS: GPIO 12 is used by Ethernet PHY power/reset"));
    // what the config in use has already stays savable, a new problem does not, an old pair on another GPIO is new
    old = c;
    assert(says(pins_check(&c, &old), NULL));
    c.uart1.rstPin = 5;
    assert(says(pins_check(&c, &old), "UART1 RST: GPIO 5 is used by button"));
    c = old;
    c.mist.btnPin = c.mist.ledPwrPin = 4;
    assert(says(pins_check(&c, &old), "LED 1: GPIO 4 is used by button"));
    // pins of an Ethernet chip that is not selected are not in use
    c = empty();
    c.eth.csPin = c.eth.mdcPin = c.uart1.rxPin = 4;
    assert(says(pins_check(&c, NULL), NULL));
    // chip limits
    c = empty();
    c.uart1.rxPin = 77;
    c.uart2.rxPin = -5;
    assert(says(pins_check(&c, NULL), "UART1 RX: GPIO 77 does not exist on this chip; UART2 RX: GPIO -5 does not exist on this chip"));
    assert(!pins_fatal(&c));
    // every pin on one GPIO: the text is cut with a count, never beyond its buffer
    c = empty();
    gpio_num_t *p;
    for (int i = 0; pins_form_field(&c, i, &p); i++) *p = 4;
    c.eth.phyType = ETH_PHY_W5500;
    const char *t = pins_check(&c, NULL);
    assert(strlen(t) < 400 && strstr(t, " more"));
    // the answer for the web page
    c = empty();
    c.mist.btnPin = c.uart1.txPin = 4;
    cJSON *j = pins_check_json(&c, NULL);
    char *s = cJSON_PrintUnformatted(j);
    assert(strstr(s, "\"used\":[[4,\"mistBtn\",\"button\"],[4,\"1uartTx\",\"UART1 TX\"]]"));
    assert(strstr(s, "\"in\":[\"ethMiso\",\"ethInt\",\"mistBtn\",\"irRx\",\"1uartRx\",\"1uartCts\",\"2uartRx\",\"2uartCts\"]"));
    assert(strstr(s, "\"bad\":[{\"id\":\"1uartTx\",\"pin\":4,\"text\":\"UART1 TX: GPIO 4 is used by button\",\"new\":true}]"));
    free(s);
    cJSON_Delete(j);
#ifdef TEST_ESP32
    c = empty();
    c.uart1.txPin = 35;
    c.mist.btnPin = 35;
    c.uart2.txPin = 9;
    assert(says(pins_check(&c, NULL), "UART1 TX: GPIO 35 is input-only; UART1 TX: GPIO 35 is used by button; "
                                      "UART2 TX: GPIO 9 is used by the flash of this chip"));
    assert(says(pins_fatal(&c), "UART2 TX: GPIO 9 is used by the flash of this chip"));
    // pins the EMAC has inside, and the clock output
    c = empty();
    c.eth.phyType = ETH_PHY_LAN8720;
    c.eth.clkMode = ETH_CLOCK_GPIO17_OUT;
    c.uart1.txPin = 22;
    c.uart1.rxPin = 17;
    assert(says(pins_check(&c, NULL), "UART1 TX: GPIO 22 is used by Ethernet RMII; UART1 RX: GPIO 17 is used by Ethernet clock"));
    c.uart1.txPin = c.uart1.rxPin = GPIO_NUM_NC;
    psram = true;
    assert(says(pins_fatal(&c), "Ethernet clock: GPIO 17 is used by the PSRAM of this chip"));
    psram = false;
#endif
}

// #420: LED 3 / RGB type round trip, a hw-config with the old keys only, the UART mux GPIO given to another function
static void test_hw420(void)
{
    ThisConfigStruct c = empty(), d = empty();
    assert(c.mist.led3Pin == GPIO_NUM_NC && c.mist.led3Plr == 1 && c.mist.ledRgb == 0);
    c.mist.led3Pin = 4;
    c.mist.led3Plr = 0;
    c.mist.ledRgb = 1;
    cJSON *o = cJSON_CreateObject();
    board_cfg_to_json(&c, o);
    board_cfg_from_json(&d, o);
    cJSON_Delete(o);
    assert(d.mist.led3Pin == 4 && d.mist.led3Plr == 0 && d.mist.ledRgb == 1);
    // old hw-config (before LED 3): new fields get their defaults, old ones are kept
    o = cJSON_Parse("{\"name\":\"old\",\"misc\":{\"ledPwr\":14,\"ledPwrPlr\":0,\"ledMode\":12,\"ledModePlr\":1,"
                    "\"uartSel\":33,\"uartSelPlr\":1}}");
    d = empty();
    board_cfg_from_json(&d, o);
    cJSON_Delete(o);
    assert(d.mist.ledPwrPin == 14 && d.mist.ledPwrPlr == 0 && d.mist.ledModePin == 12 && d.mist.uartSelPin == 33);
    assert(d.mist.led3Pin == GPIO_NUM_NC && d.mist.led3Plr == 1 && d.mist.ledRgb == 0);
    // an undefined LED type is read as separate LEDs
    o = cJSON_Parse("{\"misc\":{\"ledRgb\":7}}");
    board_cfg_from_json(&d, o);
    cJSON_Delete(o);
    assert(d.mist.ledRgb == 0);
    // the mux GPIO is free for the user: not in "used", given away = mux pin cleared, no clash reported
    c = empty();
    c.mist.uartSelPin = 33;
    cJSON *j = pins_check_json(&c, NULL);
    char *s = cJSON_PrintUnformatted(j);
    assert(strstr(s, "\"used\":[]"));
    free(s);
    cJSON_Delete(j);
    pins_free_uart_sel(&c);
    assert(c.mist.uartSelPin == 33); // nobody else has it: kept
    c.mist.led3Pin = 33;
    pins_free_uart_sel(&c);
    assert(c.mist.uartSelPin == GPIO_NUM_NC && says(pins_check(&c, NULL), NULL));
    // the chip check still covers it
    c = empty();
    c.mist.uartSelPin = 77;
    assert(says(pins_check(&c, NULL), "UART select: GPIO 77 does not exist on this chip"));
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    test_table();
    test_check();
    test_hw420();
    test_boards(argv[1]);
    puts("board_pins_test (" CHIP "): all passed");
    return 0;
}
