#include <stddef.h>
#include <stdio.h>
#include "soc/soc_caps.h"
#include "chip.h"
#include "pins.h"

// When a pin is in use. An UART or misc pin that is set always is
typedef enum { ALWAYS, ETH_ANY, ETH_SPI, ETH_EMAC, ETH_CLK, ETH_RMII } grp_t;
enum { IN, OUT }; // OUT = the firmware drives it: not for input-only pins

typedef struct
{
    uint16_t off;   // field in ThisConfigStruct; ETH_RMII: the GPIO itself
    uint8_t grp, out;
    const char *obj, *key; // board JSON: object and key in it
    const char *id;        // Hardware page: element id = form key
    const char *name;
} pin_t;

#define PIN(f, g, o, obj, key, id, name) {offsetof(ThisConfigStruct, f), g, o, obj, key, id, name}
#define RMII(gpio) {gpio, ETH_RMII, OUT, NULL, NULL, "", "Ethernet RMII"}
static const pin_t s_pins[] = {
    // wired inside the ESP32 (EMAC): TXD0, TX_EN, TXD1, RXD0, RXD1, CRS_DV and the clock pin of clkMode
    RMII(19), RMII(21), RMII(22), RMII(25), RMII(26), RMII(27),
    {0, ETH_CLK, OUT, NULL, NULL, "ethClk", "Ethernet clock"},
#define N_FIXED 7
    PIN(eth.sclkPin, ETH_SPI, OUT, "eth", "sclk", "ethSclk", "Ethernet SCLK"),
    PIN(eth.mosiPin, ETH_SPI, OUT, "eth", "mosi", "ethMosi", "Ethernet MOSI"),
    PIN(eth.misoPin, ETH_SPI, IN, "eth", "miso", "ethMiso", "Ethernet MISO"),
    PIN(eth.csPin, ETH_SPI, OUT, "eth", "cs", "ethCs", "Ethernet CS"),
    PIN(eth.intPin, ETH_SPI, IN, "eth", "int", "ethInt", "Ethernet INT"),
    PIN(eth.mdcPin, ETH_EMAC, OUT, "eth", "mdc", "ethMdc", "Ethernet MDC"),
    PIN(eth.mdiPin, ETH_EMAC, OUT, "eth", "mdio", "ethMdio", "Ethernet MDIO"),
    PIN(eth.pwrPin, ETH_ANY, OUT, "eth", "pwr", "ethPwr", "Ethernet PHY power/reset"),
    PIN(mist.btnPin, ALWAYS, IN, "misc", "btn", "mistBtn", "button"),
    PIN(mist.uartSelPin, ALWAYS, OUT, "misc", "uartSel", "mistUartSel", "UART select"),
    PIN(mist.ledModePin, ALWAYS, OUT, "misc", "ledMode", "mistLedMode", "LED 2"),
    PIN(mist.ledPwrPin, ALWAYS, OUT, "misc", "ledPwr", "mistLedPwr", "LED 1"),
    PIN(mist.led3Pin, ALWAYS, OUT, "misc", "led3", "mistLed3", "LED 3"),
    PIN(mist.oneWirePin, ALWAYS, OUT, "misc", "oneWire", "oneWire", "1-Wire"),
    PIN(mist.irTxPin, ALWAYS, OUT, "misc", "irTx", "irTx", "IR transmitter"),
    PIN(mist.irRxPin, ALWAYS, IN, "misc", "irRx", "irRx", "IR receiver"),
#define UART_PINS(n) \
    PIN(uart##n.txPin, ALWAYS, OUT, "uart" #n, "tx", #n "uartTx", "UART" #n " TX"), \
    PIN(uart##n.rxPin, ALWAYS, IN, "uart" #n, "rx", #n "uartRx", "UART" #n " RX"), \
    PIN(uart##n.rstPin, ALWAYS, OUT, "uart" #n, "rst", #n "uartRst", "UART" #n " RST"), \
    PIN(uart##n.bslPin, ALWAYS, OUT, "uart" #n, "bsl", #n "uartBsl", "UART" #n " BSL"), \
    PIN(uart##n.rtsPin, ALWAYS, OUT, "uart" #n, "rts", #n "uartRts", "UART" #n " RTS"), \
    PIN(uart##n.ctsPin, ALWAYS, IN, "uart" #n, "cts", #n "uartCts", "UART" #n " CTS")
    UART_PINS(1),
    UART_PINS(2),
};
#define N_PINS ((int)(sizeof(s_pins) / sizeof(s_pins[0])))

static gpio_num_t *field(const ThisConfigStruct *c, const pin_t *p) { return (gpio_num_t *)((char *)c + p->off); }

// GPIO of a table row in this config, -1 = not set or not in use with this Ethernet PHY
static int gpio_of(const ThisConfigStruct *c, const pin_t *p)
{
    const eth_type_t phy = c->eth.phyType;
    if ((p->grp == ETH_ANY && phy == ETH_PHY_NONE) || (p->grp == ETH_SPI && phy != ETH_PHY_W5500) ||
        (p->grp >= ETH_EMAC && (phy == ETH_PHY_NONE || phy == ETH_PHY_W5500)))
        return -1;
    if (p->grp >= ETH_CLK)
    {
#if SOC_EMAC_SUPPORTED
        static const uint8_t clk[] = {0, 0, 16, 17}; // eth_clock_mode_t
        return p->grp == ETH_RMII ? p->off : clk[c->eth.clkMode & 3];
#else
        return -1;
#endif
    }
    return *field(c, p);
}

void pins_clear(ThisConfigStruct *c)
{
    for (int i = N_FIXED; i < N_PINS; i++)
        *field(c, &s_pins[i]) = GPIO_NUM_NC;
}

void pins_from_json(ThisConfigStruct *c, const cJSON *obj)
{
    for (int i = N_FIXED; i < N_PINS; i++)
    {
        const cJSON *v = cJSON_GetObjectItem(cJSON_GetObjectItem(obj, s_pins[i].obj), s_pins[i].key);
        if (cJSON_IsNumber(v))
            *field(c, &s_pins[i]) = (gpio_num_t)v->valueint;
    }
}

void pins_to_json(const ThisConfigStruct *c, cJSON *obj)
{
    for (int i = N_FIXED; i < N_PINS; i++)
    {
        const pin_t *p = &s_pins[i];
        cJSON *o = cJSON_GetObjectItem(obj, p->obj);
        if (o && (p->grp == ALWAYS || p->grp == ETH_ANY || (p->grp == ETH_SPI) == (c->eth.phyType == ETH_PHY_W5500)))
            cJSON_AddNumberToObject(o, p->key, *field(c, p));
    }
}

// The UART mux pin has no setting in the UI: it must never lock a GPIO that the user gives to another function
void pins_free_uart_sel(ThisConfigStruct *c)
{
    if (c->mist.uartSelPin == GPIO_NUM_NC)
        return;
    for (int i = N_FIXED; i < N_PINS; i++)
    {
        if (s_pins[i].off != offsetof(ThisConfigStruct, mist.uartSelPin) && gpio_of(c, &s_pins[i]) == c->mist.uartSelPin)
        {
            c->mist.uartSelPin = GPIO_NUM_NC;
            return;
        }
    }
}

const char *pins_form_field(ThisConfigStruct *c, int i, gpio_num_t **pin)
{
    if (i < 0 || i >= N_PINS - N_FIXED)
        return NULL;
    *pin = field(c, &s_pins[i + N_FIXED]);
    return s_pins[i + N_FIXED].id;
}

// ---------- the check ----------

typedef struct
{
    const pin_t *p;
    int gpio;
    const pin_t *by;  // the pin that has this GPIO already, NULL = the chip cannot do it:
    const char *why;
    bool fatal, old;  // crashes the firmware; the config in use has the same problem
} problem_t;

typedef void (*problem_cb)(const problem_t *, void *ctx);

static void scan(const ThisConfigStruct *c, const ThisConfigStruct *old, problem_cb cb, void *ctx)
{
    uint64_t used = 0; // one bit per GPIO
    for (int i = 0; i < N_PINS; i++)
    {
        problem_t e = {.p = &s_pins[i], .gpio = gpio_of(c, &s_pins[i])};
        if (e.gpio == GPIO_NUM_NC)
            continue;
        const bool same = old && gpio_of(old, e.p) == e.gpio;
        if ((e.why = chip_pin_problem(e.gpio, e.p->out, &e.fatal)))
        {
            e.old = same;
            cb(&e, ctx);
        }
        if (e.gpio < 0 || e.gpio > 63) // no such pin, reported above
            continue;
        if (used >> e.gpio & 1)
        {
            for (e.by = s_pins; gpio_of(c, e.by) != e.gpio;)
                e.by++;
            e.fatal = false;
            e.old = same && gpio_of(old, e.by) == e.gpio;
            cb(&e, ctx);
        }
        used |= 1ULL << e.gpio;
    }
}

static int text(const problem_t *e, char *buf, size_t n)
{
    return snprintf(buf, n, "%s: GPIO %d %s%s", e->p->name, e->gpio, e->by ? "is used by " : e->why, e->by ? e->by->name : "");
}

typedef struct { char *buf; size_t size, len; int more; bool fatal; } txt_t;

static void add_text(const problem_t *e, void *ctx)
{
    txt_t *t = ctx;
    if (e->old || (t->fatal && !e->fatal))
        return;
    char s[96];
    const int n = text(e, s, sizeof(s));
    if (t->more || t->len + n + 20 > t->size) // room for ", ..and 99 more"
        t->more++;
    else
        t->len += snprintf(t->buf + t->len, t->size - t->len, "%s%s", t->len ? "; " : "", s);
}

static const char *check(const ThisConfigStruct *c, const ThisConfigStruct *old, bool fatal)
{
    static char buf[400];
    txt_t t = {.buf = buf, .size = sizeof(buf), .fatal = fatal};
    scan(c, old, add_text, &t);
    if (t.more)
        snprintf(buf + t.len, sizeof(buf) - t.len, "; and %d more", t.more);
    return t.len ? buf : NULL;
}

const char *pins_check(const ThisConfigStruct *c, const ThisConfigStruct *old) { return check(c, old, false); }
const char *pins_fatal(const ThisConfigStruct *c) { return check(c, NULL, true); }

static void add_json(const problem_t *e, void *ctx)
{
    char s[96];
    text(e, s, sizeof(s));
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", e->p->id);
    cJSON_AddNumberToObject(o, "pin", e->gpio);
    cJSON_AddStringToObject(o, "text", s);
    cJSON_AddBoolToObject(o, "new", !e->old);
    cJSON_AddItemToArray(ctx, o);
}

cJSON *pins_check_json(const ThisConfigStruct *c, const ThisConfigStruct *old)
{
    cJSON *o = cJSON_CreateObject(), *used = cJSON_AddArrayToObject(o, "used"), *in = cJSON_AddArrayToObject(o, "in");
    for (int i = 0; i < N_PINS; i++)
    {
        const pin_t *p = &s_pins[i];
        const int g = gpio_of(c, p);
        if (g != GPIO_NUM_NC && p->off != offsetof(ThisConfigStruct, mist.uartSelPin)) // free for the user, see pins_free_uart_sel
        {
            cJSON *u = cJSON_CreateArray();
            cJSON_AddItemToArray(u, cJSON_CreateNumber(g));
            cJSON_AddItemToArray(u, cJSON_CreateString(p->id));
            cJSON_AddItemToArray(u, cJSON_CreateString(p->name));
            cJSON_AddItemToArray(used, u);
        }
        if (!p->out)
            cJSON_AddItemToArray(in, cJSON_CreateString(p->id));
    }
    scan(c, old, add_json, cJSON_AddArrayToObject(o, "bad"));
    return o;
}
