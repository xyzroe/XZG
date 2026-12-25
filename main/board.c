#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "sdkconfig.h"
#include "esp_log.h"
#include "driver/gpio.h"
#include "soc/soc_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "chip.h"
#include "zb_autodetect.h"
#include "eth.h"
#include "utils/logic.h"

static const char *TAG = "board";
static const char *candKey = "hw-cand";

void saveJsonToNvs(const char *key, const cJSON *json);
cJSON *loadJsonFromNvs(const char *key);

static const char *phyNames[] = {"LAN8720", "TLK110", "DP83848", "IP101", "RTL8201", "KSZ80XX", "GENERIC", "W5500"};
static const char *clkNames[] = {"0_IN", "0_OUT", "16_OUT", "17_OUT"};

const char *board_phy_name(eth_type_t phy)
{
    if (phy < 0 || phy >= ETH_PHY_MAX)
    {
        return "None";
    }
    return phyNames[phy];
}

eth_type_t board_phy_from_name(const char *name)
{
    if (name == NULL)
    {
        return ETH_PHY_NONE;
    }
    for (int i = 0; i < ETH_PHY_MAX; i++)
    {
        if (strcasecmp(name, phyNames[i]) == 0)
        {
            return (eth_type_t)i;
        }
    }
    // LAN8710/LAN8742 etc. are handled by the same lan87xx driver
    if (strncasecmp(name, "LAN87", 5) == 0)
    {
        return ETH_PHY_LAN8720;
    }
    if (strncasecmp(name, "KSZ80", 5) == 0)
    {
        return ETH_PHY_KSZ80XX;
    }
    return ETH_PHY_NONE;
}

const char *board_clk_name(eth_clock_mode_t clk)
{
    if (clk > ETH_CLOCK_GPIO17_OUT)
    {
        return clkNames[0];
    }
    return clkNames[clk];
}

eth_clock_mode_t board_clk_from_name(const char *name)
{
    for (int i = 0; i < 4; i++)
    {
        if (name && strcmp(name, clkNames[i]) == 0)
        {
            return (eth_clock_mode_t)i;
        }
    }
    return ETH_CLOCK_GPIO0_IN;
}

static int jint(const cJSON *obj, const char *key, int def)
{
    const cJSON *item = cJSON_GetObjectItem(obj, key);
    return cJSON_IsNumber(item) ? item->valueint : def;
}

static void jstr(const cJSON *obj, const char *key, char *dst, size_t size)
{
    const cJSON *item = cJSON_GetObjectItem(obj, key);
    if (cJSON_IsString(item))
    {
        strlcpy(dst, item->valuestring, size);
    }
}

// key <-> struct field table shared by from_json / to_json (def used when !use_cur and key is absent)
typedef struct { const char *key; uint8_t off, size; int8_t def; } fld_t;
#define FLD(T, f, k, d) {k, offsetof(T, f), sizeof(((T *)0)->f), d}
static const fld_t uart_flds[] = {
    FLD(UartConfig, txPin, "tx", 0), FLD(UartConfig, rxPin, "rx", 0), FLD(UartConfig, rstPin, "rst", 0),
    FLD(UartConfig, bslPin, "bsl", 0), FLD(UartConfig, rtsPin, "rts", 0), FLD(UartConfig, ctsPin, "cts", 0),
    FLD(UartConfig, baudRate, "baud", 0), FLD(UartConfig, dataBits, "dataBits", 0), FLD(UartConfig, parity, "parity", 0),
    FLD(UartConfig, stopBits, "stopBits", 0), FLD(UartConfig, flowCtrl, "flowCtrl", 0), FLD(UartConfig, tcpPort, "tcpPort", 0),
    FLD(UartConfig, uartLink, "link", 0), FLD(UartConfig, uartRole, "role", 0), FLD(UartConfig, mode, "mode", 0),
    FLD(UartConfig, rstPlr, "rstPlr", 0), FLD(UartConfig, bslPlr, "bslPlr", 0),
};
static const fld_t misc_flds[] = {
    FLD(MistConfig, btnPin, "btn", GPIO_NUM_NC), FLD(MistConfig, btnPlr, "btnPlr", 1),
    FLD(MistConfig, uartSelPin, "uartSel", GPIO_NUM_NC), FLD(MistConfig, uartSelPlr, "uartSelPlr", 1),
    FLD(MistConfig, ledModePin, "ledMode", GPIO_NUM_NC), FLD(MistConfig, ledModePlr, "ledModePlr", 1),
    FLD(MistConfig, ledPwrPin, "ledPwr", GPIO_NUM_NC), FLD(MistConfig, ledPwrPlr, "ledPwrPlr", 1),
    FLD(MistConfig, oneWirePin, "oneWire", GPIO_NUM_NC),
    FLD(MistConfig, irTxPin, "irTx", GPIO_NUM_NC), FLD(MistConfig, irTxPlr, "irTxPlr", 1),
    FLD(MistConfig, irRxPin, "irRx", GPIO_NUM_NC), FLD(MistConfig, irRxPlr, "irRxPlr", 0),
};

static int fld_get(const void *base, const fld_t *f)
{
    const char *p = (const char *)base + f->off;
    return f->size == 1 ? *(const uint8_t *)p : f->size == 2 ? *(const uint16_t *)p : *(const int *)p;
}

static void fld_set(void *base, const fld_t *f, int v)
{
    char *p = (char *)base + f->off;
    if (f->size == 1)
        *(uint8_t *)p = v;
    else if (f->size == 2)
        *(uint16_t *)p = v;
    else
        *(int *)p = v;
}

static void flds_from_json(void *base, const cJSON *obj, const fld_t *t, int n, bool use_cur)
{
    for (int i = 0; i < n; i++)
    {
        fld_set(base, &t[i], jint(obj, t[i].key, use_cur ? fld_get(base, &t[i]) : t[i].def));
    }
}

static void flds_to_json(const void *base, cJSON *obj, const fld_t *t, int n)
{
    for (int i = 0; i < n; i++)
    {
        cJSON_AddNumberToObject(obj, t[i].key, fld_get(base, &t[i]));
    }
}

static void uart_defaults(UartConfig *u, uint16_t port)
{
    memset(u, 0, sizeof(*u));
    u->txPin = u->rxPin = u->rstPin = u->bslPin = u->rtsPin = u->ctsPin = GPIO_NUM_NC;
    u->baudRate = 12; // 9600 * 12 = 115200
    u->dataBits = 8;
    u->stopBits = 1;
    u->tcpPort = port;
    u->uartLink = LAN;
    u->uartRole = UART_ROLE_RAW;
}

void board_cfg_defaults(ThisConfigStruct *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->status = HW_UNKNOWN;
    cfg->eth.phyType = ETH_PHY_NONE;
    cfg->eth.addr = -1;
    cfg->eth.pwrPin = cfg->eth.mdcPin = cfg->eth.mdiPin = GPIO_NUM_NC;
    cfg->eth.sclkPin = cfg->eth.mosiPin = cfg->eth.misoPin = cfg->eth.csPin = cfg->eth.intPin = GPIO_NUM_NC;
    cfg->eth.spiHost = 2;
    cfg->eth.spiMhz = 20;
    uart_defaults(&cfg->uart1, 6638);
    uart_defaults(&cfg->uart2, 6639);
    cfg->uart2.uartLink = OFF;
    cfg->mist.btnPin = cfg->mist.uartSelPin = cfg->mist.ledModePin = cfg->mist.ledPwrPin = cfg->mist.oneWirePin = GPIO_NUM_NC;
    cfg->mist.irTxPin = cfg->mist.irRxPin = GPIO_NUM_NC;
    cfg->mist.irTxPlr = 1;
    cfg->mist.irRxPlr = 0;
    cfg->mist.btnPlr = cfg->mist.uartSelPlr = cfg->mist.ledModePlr = cfg->mist.ledPwrPlr = 1;
}

static void uart_from_json(UartConfig *u, const cJSON *obj)
{
    if (!cJSON_IsObject(obj))
    {
        return;
    }
    flds_from_json(u, obj, uart_flds, sizeof(uart_flds) / sizeof(*uart_flds), true);
    if (u->uartRole < 0 || u->uartRole >= UART_ROLE_MAX)
        u->uartRole = UART_ROLE_RAW; // stale value -> raw
    if (u->mode < 0 || u->mode >= PORT_MODE_MAX)
        u->mode = PORT_MODE_NET;
    if (u->uartLink == OFF && u->txPin != GPIO_NUM_NC && u->rxPin != GPIO_NUM_NC)
        u->uartLink = LAN; // pins assigned = port exists (the web UI has no separate link switch)
}

// Applies only the keys present in obj, so a board entry can be laid over defaults.
void board_cfg_from_json(ThisConfigStruct *cfg, const cJSON *obj)
{
    jstr(obj, "name", cfg->board, sizeof(cfg->board));
    jstr(obj, "vendor", cfg->vendor, sizeof(cfg->vendor));
    jstr(obj, "logo", cfg->logo, sizeof(cfg->logo));
    jstr(obj, "css", cfg->css, sizeof(cfg->css));
    cfg->status = jint(obj, "status", cfg->status);
    cfg->tempOffset = jint(obj, "tempOffset", cfg->tempOffset);

    const cJSON *eth = cJSON_GetObjectItem(obj, "eth");
    if (cJSON_IsObject(eth))
    {
        const cJSON *phy = cJSON_GetObjectItem(eth, "phy");
        cfg->eth.phyType = board_phy_from_name(cJSON_IsString(phy) ? phy->valuestring : NULL);
        cfg->eth.addr = jint(eth, "addr", -1);
        cfg->eth.pwrPin = jint(eth, "pwr", GPIO_NUM_NC);
        cfg->eth.mdcPin = jint(eth, "mdc", GPIO_NUM_NC);
        cfg->eth.mdiPin = jint(eth, "mdio", GPIO_NUM_NC);
        const cJSON *clk = cJSON_GetObjectItem(eth, "clk");
        cfg->eth.clkMode = board_clk_from_name(cJSON_IsString(clk) ? clk->valuestring : NULL);
        cfg->eth.spiHost = jint(eth, "host", 2);
        cfg->eth.sclkPin = jint(eth, "sclk", GPIO_NUM_NC);
        cfg->eth.mosiPin = jint(eth, "mosi", GPIO_NUM_NC);
        cfg->eth.misoPin = jint(eth, "miso", GPIO_NUM_NC);
        cfg->eth.csPin = jint(eth, "cs", GPIO_NUM_NC);
        cfg->eth.intPin = jint(eth, "int", GPIO_NUM_NC);
        cfg->eth.spiMhz = jint(eth, "mhz", 20);
    }
    else if (cJSON_GetObjectItem(obj, "name"))
    {
        // board entry without "eth" = board has no Ethernet
        cfg->eth.phyType = ETH_PHY_NONE;
    }

    uart_from_json(&cfg->uart1, cJSON_GetObjectItem(obj, "uart1"));
    uart_from_json(&cfg->uart2, cJSON_GetObjectItem(obj, "uart2"));

    const cJSON *misc = cJSON_GetObjectItem(obj, "misc");
    if (cJSON_IsObject(misc))
    {
        flds_from_json(&cfg->mist, misc, misc_flds, sizeof(misc_flds) / sizeof(*misc_flds), false);
    }
}

static cJSON *uart_to_json(const UartConfig *u)
{
    cJSON *o = cJSON_CreateObject();
    flds_to_json(u, o, uart_flds, sizeof(uart_flds) / sizeof(*uart_flds));
    return o;
}

void board_cfg_to_json(const ThisConfigStruct *cfg, cJSON *obj)
{
    cJSON_AddStringToObject(obj, "name", cfg->board);
    cJSON_AddStringToObject(obj, "vendor", cfg->vendor);
    cJSON_AddStringToObject(obj, "logo", cfg->logo);
    cJSON_AddStringToObject(obj, "css", cfg->css);
    cJSON_AddNumberToObject(obj, "status", cfg->status);
    cJSON_AddNumberToObject(obj, "tempOffset", cfg->tempOffset);

    if (cfg->eth.phyType != ETH_PHY_NONE)
    {
        cJSON *eth = cJSON_AddObjectToObject(obj, "eth");
        cJSON_AddStringToObject(eth, "phy", board_phy_name(cfg->eth.phyType));
        cJSON_AddNumberToObject(eth, "addr", cfg->eth.addr);
        cJSON_AddNumberToObject(eth, "pwr", cfg->eth.pwrPin);
        if (cfg->eth.phyType == ETH_PHY_W5500)
        {
            cJSON_AddNumberToObject(eth, "host", cfg->eth.spiHost);
            cJSON_AddNumberToObject(eth, "sclk", cfg->eth.sclkPin);
            cJSON_AddNumberToObject(eth, "mosi", cfg->eth.mosiPin);
            cJSON_AddNumberToObject(eth, "miso", cfg->eth.misoPin);
            cJSON_AddNumberToObject(eth, "cs", cfg->eth.csPin);
            cJSON_AddNumberToObject(eth, "int", cfg->eth.intPin);
            cJSON_AddNumberToObject(eth, "mhz", cfg->eth.spiMhz);
        }
        else
        {
            cJSON_AddNumberToObject(eth, "mdc", cfg->eth.mdcPin);
            cJSON_AddNumberToObject(eth, "mdio", cfg->eth.mdiPin);
            cJSON_AddStringToObject(eth, "clk", board_clk_name(cfg->eth.clkMode));
        }
    }

    cJSON_AddItemToObject(obj, "uart1", uart_to_json(&cfg->uart1));
    cJSON_AddItemToObject(obj, "uart2", uart_to_json(&cfg->uart2));

    cJSON *misc = cJSON_AddObjectToObject(obj, "misc");
    flds_to_json(&cfg->mist, misc, misc_flds, sizeof(misc_flds) / sizeof(*misc_flds));
}

cJSON *boards_load(void)
{
    FILE *f = fopen(BOARDS_FILE, "r");
    if (!f)
    {
        ESP_LOGE(TAG, "%s not found", BOARDS_FILE);
        return NULL;
    }
    struct stat st;
    if (stat(BOARDS_FILE, &st) != 0 || st.st_size <= 0)
    {
        fclose(f);
        return NULL;
    }
    char *buf = malloc(st.st_size + 1);
    if (!buf)
    {
        fclose(f);
        return NULL;
    }
    size_t n = fread(buf, 1, st.st_size, f);
    buf[n] = '\0';
    fclose(f);
    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root)
    {
        ESP_LOGE(TAG, "%s: JSON parse error", BOARDS_FILE);
    }
    return root;
}

const cJSON *boards_find(const cJSON *root, const char *name)
{
    const cJSON *b;
    cJSON_ArrayForEach(b, cJSON_GetObjectItem(root, "boards"))
    {
        const cJSON *n = cJSON_GetObjectItem(b, "name");
        if (cJSON_IsString(n) && strcmp(n->valuestring, name) == 0)
        {
            return b;
        }
    }
    return NULL;
}

static bool eth_cfg_equal(const EthConfig *a, const EthConfig *b)
{
    return a->phyType == b->phyType && a->addr == b->addr && a->pwrPin == b->pwrPin && a->mdcPin == b->mdcPin &&
           a->mdiPin == b->mdiPin && a->clkMode == b->clkMode && a->spiHost == b->spiHost && a->sclkPin == b->sclkPin &&
           a->mosiPin == b->mosiPin && a->misoPin == b->misoPin && a->csPin == b->csPin && a->intPin == b->intPin &&
           a->spiMhz == b->spiMhz;
}

// Button must read its idle level most of the time; a floating/pressed pin means wrong board.
static bool button_ok(const MistConfig *m)
{
    if (m->btnPin < 0 || m->btnPin >= GPIO_NUM_MAX)
    {
        return true;
    }
    gpio_reset_pin(m->btnPin);
    gpio_set_direction(m->btnPin, GPIO_MODE_INPUT);
    int pressed = 0;
    for (int i = 0; i < 10; i++)
    {
        if (gpio_get_level(m->btnPin) != m->btnPlr)
        {
            pressed++;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    gpio_reset_pin(m->btnPin);
    return pressed <= 5;
}

#define MAX_ETH_VARIANTS 16

// A pin of the profile that this chip needs for its PSRAM (chip_psram_pin()), -1 = none
int board_psram_clash(const ThisConfigStruct *c)
{
    const int clk = c->eth.phyType == ETH_PHY_NONE || c->eth.phyType == ETH_PHY_W5500 ? -1
                    : c->eth.clkMode == ETH_CLOCK_GPIO16_OUT ? 16 : c->eth.clkMode == ETH_CLOCK_GPIO17_OUT ? 17 : -1;
    const EthConfig *e = &c->eth;
    const MistConfig *m = &c->mist;
    const int pins[] = {clk, e->pwrPin, e->mdcPin, e->mdiPin, m->btnPin, m->uartSelPin, m->ledModePin, m->ledPwrPin, m->oneWirePin, m->irTxPin, m->irRxPin,
                        c->uart1.txPin, c->uart1.rxPin, c->uart1.rstPin, c->uart1.bslPin, c->uart1.rtsPin, c->uart1.ctsPin,
                        c->uart2.txPin, c->uart2.rxPin, c->uart2.rstPin, c->uart2.bslPin, c->uart2.rtsPin, c->uart2.ctsPin};
    for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); i++)
        if (chip_psram_pin(pins[i]))
            return pins[i];
    return -1;
}

// Optional "chip" key of a board entry (default "esp32") must equal the build target, so an S3 build never probes the
// ESP32 table and the reverse. A board that uses a PSRAM pin of this chip is another board, and its probe would cut the PSRAM off.
static bool board_chip_ok(const cJSON *b)
{
    const cJSON *c = cJSON_GetObjectItem(b, "chip");
    if (strcmp(cJSON_IsString(c) ? c->valuestring : "esp32", CONFIG_IDF_TARGET) != 0)
        return false;
    ThisConfigStruct t;
    board_cfg_defaults(&t);
    board_cfg_from_json(&t, b);
    return board_psram_clash(&t) < 0;
}

// A PHY enabled by a probe would keep answering MDIO during the probes that follow and give a false match for another
// variant. So right after its probe the variant's power pin is pulled LOW for a moment (PHY off) and then handed back
// in its default state - nothing stays driven, so the pins of the variants still to be tested are never touched.
static void power_off_variant(const EthConfig *cur)
{
    gpio_num_t p = cur->pwrPin;
    if (p >= 0 && p < GPIO_NUM_MAX && p != cur->mdcPin && p != cur->mdiPin)
    {
        gpio_reset_pin(p);
        gpio_set_direction(p, GPIO_MODE_OUTPUT);
        gpio_set_level(p, 0);
        vTaskDelay(pdMS_TO_TICKS(100));
        gpio_reset_pin(p);
    }
}

// Detect after a warm restart: the PHY of the running board is still powered through its own pin and answers the probe of
// any variant with the same MDIO address (LilyZig, pwr 5, on an Olizig, pwr 12). So all PHYs go off before the first
// probe. Short pulses one after the other, as after a probe: no pin stays driven (see power_off_variant()).
static void power_off_all(const EthConfig *all, int cnt)
{
    uint64_t done = 0;
    for (int i = 0; i < cnt; i++)
    {
        gpio_num_t p = all[i].pwrPin;
        if (p < 0 || p >= GPIO_NUM_MAX || (done & (1ULL << p)))
        {
            continue;
        }
        done |= 1ULL << p;
        power_off_variant(&all[i]);
    }
}

static void release_pwr_pins(const EthConfig *all, int cnt)
{
    for (int i = 0; i < cnt; i++)
    {
        if (all[i].pwrPin >= 0 && all[i].pwrPin < GPIO_NUM_MAX)
        {
            gpio_reset_pin(all[i].pwrPin);
        }
    }
}

// Collects distinct ETH configs of all boards
static int collect_eth_variants(const cJSON *root, EthConfig *out)
{
    int cnt = 0;
    const cJSON *b;
    cJSON_ArrayForEach(b, cJSON_GetObjectItem(root, "boards"))
    {
        if (!board_chip_ok(b))
        {
            continue;
        }
        ThisConfigStruct c;
        board_cfg_defaults(&c);
        board_cfg_from_json(&c, b);
        if (c.eth.phyType == ETH_PHY_NONE)
        {
            continue;
        }
        bool known = false;
        for (int i = 0; i < cnt && !known; i++)
        {
            known = eth_cfg_equal(&out[i], &c.eth);
        }
        if (!known && cnt < MAX_ETH_VARIANTS)
        {
            out[cnt++] = c.eth;
        }
    }
    return cnt;
}

// What a port is used for is the user's setting, not a property of the board: old[] = modes before the profile was applied
static void keep_uart_modes(ThisConfigStruct *cfg, const cJSON *board, const port_mode_t old[2])
{
    UartConfig *u[2] = {&cfg->uart1, &cfg->uart2};
    int user[2], prof[2], out[2];
    bool on[2], radio[2];
    for (int i = 0; i < 2; i++)
    {
        user[i] = old[i];
        prof[i] = cJSON_GetObjectItem(cJSON_GetObjectItem(board, i ? "uart2" : "uart1"), "mode") ? (int)u[i]->mode : -1;
        on[i] = uart_cfg_on(u[i]);
        radio[i] = u[i]->uartRole != UART_ROLE_RAW;
    }
    port_modes_pick(user, prof, on, radio, out);
    for (int i = 0; i < 2; i++)
        u[i]->mode = (port_mode_t)out[i];
}

void board_apply(ThisConfigStruct *cfg, const cJSON *board)
{
    uint8_t tempOffset = cfg->tempOffset;
    const port_mode_t modes[2] = {cfg->uart1.mode, cfg->uart2.mode};
    board_cfg_defaults(cfg);
    board_cfg_from_json(cfg, board);
    cfg->tempOffset = tempOffset;
    keep_uart_modes(cfg, board, modes);
}

void board_detect(ThisConfigStruct *cfg)
{
    char prev[sizeof(cfg->board)]; // "detect again": the board selected before, "" on a new device
    strlcpy(prev, cfg->board, sizeof(prev));
    ThisConfigStruct *old = malloc(sizeof(*old)); // heap: the main task stack is small
    if (old)
    {
        *old = *cfg;
    }
    cJSON *root = boards_load();
    cJSON *cands = cJSON_CreateArray();
    const cJSON *first = NULL;
    uart_role_t detected_role = UART_ROLE_RAW;
    int first_rst = -1, first_bsl = -1, first_rstAct = 0, first_bslAct = 0;
    zb_detect_t detected = {.role = UART_ROLE_RAW};

    if (root)
    {
        EthConfig variants[MAX_ETH_VARIANTS];
        bool result[MAX_ETH_VARIANTS];
        int varCnt = collect_eth_variants(root, variants);
        power_off_all(variants, varCnt);
        for (int i = 0; i < varCnt; i++)
        {
            result[i] = eth_probe(&variants[i]) == ESP_OK;
            power_off_variant(&variants[i]);
            ESP_LOGI(TAG, "ETH %s a%d pwr%d %s: %s", board_phy_name(variants[i].phyType), variants[i].addr,
                     variants[i].pwrPin, board_clk_name(variants[i].clkMode), result[i] ? "OK" : "no");
        }
        release_pwr_pins(variants, varCnt);

        // Pass 1: ETH + button candidates. Boards without Ethernet are only considered when the radio answers.
        typedef struct { const cJSON *b; char name[32]; int tx, rx, rst, bsl, rstAct, bslAct, baud; uart_role_t want; bool noEth; } cand_t;
        cand_t *cl = calloc(40, sizeof(cand_t)); // heap: the main task stack is small
        if (!cl)
        {
            goto done;
        }
        int cc = 0;
        const cJSON *b;
        cJSON_ArrayForEach(b, cJSON_GetObjectItem(root, "boards"))
        {
            if (!board_chip_ok(b))
            {
                continue;
            }
            ThisConfigStruct c;
            board_cfg_defaults(&c);
            board_cfg_from_json(&c, b);
            bool noEth = c.eth.phyType == ETH_PHY_NONE;
            if (!noEth)
            {
                int idx = -1;
                for (int i = 0; i < varCnt && idx < 0; i++)
                {
                    if (eth_cfg_equal(&variants[i], &c.eth))
                    {
                        idx = i;
                    }
                }
                if (idx < 0 || !result[idx])
                {
                    continue;
                }
                if (!button_ok(&c.mist))
                {
                    ESP_LOGI(TAG, "%s: btn %d bad", c.board, c.mist.btnPin);
                    continue;
                }
            }
            if (cc < 40)
            {
                strlcpy(cl[cc].name, c.board, sizeof(cl[cc].name));
                cl[cc].b = b;
                cl[cc].tx = c.uart1.txPin;
                cl[cc].rx = c.uart1.rxPin;
                cl[cc].rst = c.uart1.rstPin;
                cl[cc].bsl = c.uart1.bslPin;
                cl[cc].rstAct = c.uart1.rstPlr;
                cl[cc].bslAct = c.uart1.bslPlr;
                cl[cc].baud = c.uart1.baudRate * 9600;
                cl[cc].want = c.uart1.uartRole; // explicit "role" in boards.json, else RAW (= any)
                cl[cc].noEth = noEth;
                cc++;
            }
        }

        // Pass 2: Zigbee radio on the board's UART pins (ZNP / EZSP). Same pin pair = one probe.
        int *ptx = calloc(40, sizeof(int)), *prx = calloc(40, sizeof(int));
        uart_role_t *pwant = calloc(40, sizeof(uart_role_t));
        zb_detect_t *pres = calloc(40, sizeof(zb_detect_t));
        if (!ptx || !prx || !pres || !pwant)
        {
            free(ptx);
            free(prx);
            free(pres);
            free(pwant);
            free(cl);
            goto done;
        }
        int pc = 0;
        bool anyRadio = false;
        detected_role = UART_ROLE_RAW;
        for (int i = 0; i < cc; i++)
        {
            int k = 0;
            while (k < pc && !(ptx[k] == cl[i].tx && prx[k] == cl[i].rx && pwant[k] == cl[i].want))
            {
                k++;
            }
            if (k == pc)
            {
                ptx[pc] = cl[i].tx;
                prx[pc] = cl[i].rx;
                pwant[pc] = cl[i].want;
                zb_detect_cfg_t dc = {.tx = cl[i].tx, .rx = cl[i].rx, .rst = cl[i].rst, .bsl = cl[i].bsl,
                                      .rstAct = cl[i].rstAct, .bslAct = cl[i].bslAct, .prefBaud = cl[i].baud,
                                      .want = cl[i].want, .mayReset = !cl[i].noEth && cl[i].want == UART_ROLE_EZSP};
                zb_autodetect(&dc, &pres[pc]);
                pc++;
            }
            anyRadio |= pres[k].role != UART_ROLE_RAW;
        }
        const char **names = calloc(40, sizeof(char *)); // matches (cl[].name) and their index in cl
        int *hit = calloc(40, sizeof(int)), nh = 0;
        for (int i = 0; names && hit && i < cc; i++)
        {
            int k = 0;
            while (!(ptx[k] == cl[i].tx && prx[k] == cl[i].rx && pwant[k] == cl[i].want))
            {
                k++;
            }
            uart_role_t got = pres[k].role;
            bool keep = true;
            if (anyRadio)
            {
                // some radio answered somewhere: keep only boards whose pins answer and whose role fits
                keep = got != UART_ROLE_RAW && (cl[i].want == UART_ROLE_RAW || cl[i].want == got);
            }
            else
            {
                keep = !cl[i].noEth; // silent radio: ETH match only
            }
            if (!keep)
            {
                ESP_LOGI(TAG, "%s: drop, role %d!=%d", cl[i].name, got, cl[i].want);
                continue;
            }
            ESP_LOGI(TAG, "cand %s (role %d)", cl[i].name, got);
            cJSON_AddItemToArray(cands, cJSON_CreateString(cl[i].name));
            names[nh] = cl[i].name;
            hit[nh++] = i;
        }
        const int pick = board_pick(names, nh, prev);
        if (pick >= 0)
        {
            const cand_t *w = &cl[hit[pick]];
            int k = 0;
            while (!(ptx[k] == w->tx && prx[k] == w->rx && pwant[k] == w->want))
            {
                k++;
            }
            first = w->b;
            detected = pres[k];
            detected_role = detected.role;
            first_rst = w->rst;
            first_bsl = w->bsl;
            first_rstAct = w->rstAct;
            first_bslAct = w->bslAct;
        }
        free(names);
        free(hit);
        free(ptx);
        free(prx);
        free(pres);
        free(pwant);
        free(cl);
        if (first && detected_role == UART_ROLE_ZSTACK)
        {
            zb_autodetect_restore(first_rst, first_rstAct, first_bsl, first_bslAct);
        }
    }
done:

    int cnt = cJSON_GetArraySize(cands);
    uint8_t tempOffset = cfg->tempOffset;
    const port_mode_t modes[2] = {cfg->uart1.mode, cfg->uart2.mode};
    board_cfg_defaults(cfg);
    cfg->tempOffset = tempOffset;
    if (cnt > 0)
    {
        board_cfg_from_json(cfg, first);
        if (detected_role != UART_ROLE_RAW)
        {
            cfg->uart1.uartRole = detected_role;
            if (detected.baud >= 9600 && detected.baud % 9600 == 0 && detected.baud / 9600 < 256)
            {
                cfg->uart1.baudRate = detected.baud / 9600; // the baud the radio really answered at
            }
            cfg->uart1.bslPlr = detected.bslAct ? 1 : 0;
        }
        keep_uart_modes(cfg, first, modes);
        cfg->status = cnt == 1 || strcmp(cfg->board, prev) == 0 ? HW_AUTO : HW_CONFIRM; // the known board still fits: nothing to ask
    }
    else
    {
        strlcpy(cfg->board, "Unknown", sizeof(cfg->board));
        cfg->status = HW_MANUAL;
    }
    if (old && prev[0])
    {
        bool newPhy = cnt > 0 && eth_probe(&cfg->eth) == ESP_OK;
        bool oldPhy = !newPhy && eth_probe(&old->eth) == ESP_OK; // ETH_PHY_NONE = false
        if (board_keep_old(true, cnt > 0, newPhy, oldPhy))
        {
            ESP_LOGW(TAG, "'%s': no Ethernet PHY, '%s' stays (its PHY: %s)", cfg->board, prev, oldPhy ? "ok" : "silent");
            *cfg = *old;
            cfg->status = cnt > 0 ? HW_CONFIRM : HW_MANUAL; // the user has to look at it
        }
    }
    free(old);
    ESP_LOGW(TAG, "detect: %d cand, '%s', st %d", cnt, cfg->board, cfg->status);

    saveJsonToNvs(candKey, cands);
    cJSON_Delete(cands);
    cJSON_Delete(root);
}

cJSON *board_candidates(void)
{
    cJSON *c = loadJsonFromNvs(candKey);
    return c ? c : cJSON_CreateArray();
}

bool board_needs_attention(const ThisConfigStruct *cfg)
{
    return cfg->status == HW_CONFIRM || cfg->status == HW_MANUAL;
}

bool uart_cfg_on(const UartConfig *u)
{
    return u->uartLink != OFF && u->rxPin != GPIO_NUM_NC && u->txPin != GPIO_NUM_NC && GPIO_IS_VALID_GPIO(u->rxPin) &&
           GPIO_IS_VALID_OUTPUT_GPIO(u->txPin); // same test the bridge applies at start
}

int board_uart_with_mode(const ThisConfigStruct *cfg, port_mode_t m)
{
    return cfg->uart1.mode == m ? 1 : cfg->uart2.mode == m ? 2 : 0;
}

// The one check of the UART port modes (UARTs page, Zigbee page, USB commands): NULL = ok, else the error text
const char *board_uart_modes_check(const ThisConfigStruct *cfg)
{
    const UartConfig *u[2] = {&cfg->uart1, &cfg->uart2};
    if (u[0]->mode == u[1]->mode && u[0]->mode != PORT_MODE_NET)
        return u[0]->mode == PORT_MODE_USB ? "USB bridge: only one UART" : "Zigbee coordinator: only one UART";
    for (int i = 0; i < 2; i++)
    {
        if (u[i]->mode == PORT_MODE_NET)
            continue;
        if (!uart_cfg_on(u[i]))
            return "That UART is not configured (pins)";
        if (u[i]->mode != PORT_MODE_LOCAL)
            continue;
#if !CONFIG_XZG_ZIGBEE
        return "Zigbee coordinator: not in this firmware";
#endif
        if (u[i]->uartRole == UART_ROLE_RAW)
            return "Zigbee coordinator: set the radio role of that UART (Hardware page)";
    }
    return NULL;
}

// UART pins vs Ethernet (RMII fixed pins on the internal EMAC, MDC/MDIO/PHY power, SPI PHY pins), the misc pins and
// each other: a UART on the PHY power pin (GPIO12 on T-ETH-Lite) cuts the network off. NULL = ok, else the error text
const char *board_pins_check(const ThisConfigStruct *c)
{
    static char err[72];
    const int ps = board_psram_clash(c);
    if (ps >= 0)
    {
        snprintf(err, sizeof(err), "GPIO %d is used by the PSRAM of this chip", ps);
        return err;
    }
    struct { int pin; const char *name; } used[24];
    int n = 0;
#define USE(p, s) do { if ((p) >= 0) { used[n].pin = (p); used[n++].name = (s); } } while (0)
    const EthConfig *e = &c->eth;
    if (e->phyType == ETH_PHY_W5500)
    {
        USE(e->sclkPin, "Ethernet SCLK"); USE(e->mosiPin, "Ethernet MOSI"); USE(e->misoPin, "Ethernet MISO");
        USE(e->csPin, "Ethernet CS"); USE(e->intPin, "Ethernet INT");
    }
    else if (e->phyType != ETH_PHY_NONE)
    {
        USE(e->mdcPin, "Ethernet MDC"); USE(e->mdiPin, "Ethernet MDIO");
#if SOC_EMAC_SUPPORTED
        static const int rmii[] = {19, 21, 22, 25, 26, 27}; // ESP32 EMAC: TXD0, TX_EN, TXD1, RXD0, RXD1, CRS_DV
        for (int i = 0; i < 6; i++) USE(rmii[i], "Ethernet RMII");
        static const int clk[] = {0, 0, 16, 17};
        USE(clk[e->clkMode & 3], "Ethernet clock");
#endif
    }
    if (e->phyType != ETH_PHY_NONE) USE(e->pwrPin, "Ethernet PHY power/reset");
    const MistConfig *m = &c->mist;
    USE(m->btnPin, "button"); USE(m->uartSelPin, "UART select"); USE(m->ledModePin, "mode LED");
    USE(m->ledPwrPin, "power LED"); USE(m->oneWirePin, "1-Wire");
    static const char *const pn[] = {"TX", "RX", "RST", "BSL", "RTS", "CTS"};
    const UartConfig *u[2] = {&c->uart1, &c->uart2};
    for (int i = 0; i < 2; i++)
    {
        const int pp[6] = {u[i]->txPin, u[i]->rxPin, u[i]->rstPin, u[i]->bslPin, u[i]->rtsPin, u[i]->ctsPin};
        for (int k = 0; k < 6; k++)
        {
            if (pp[k] < 0) continue;
            for (int j = 0; j < n; j++)
                if (used[j].pin == pp[k])
                {
                    snprintf(err, sizeof(err), "UART%d %s: GPIO %d is used by %s", i + 1, pn[k], pp[k], used[j].name);
                    return err;
                }
            used[n].pin = pp[k];
            used[n++].name = i ? "UART2" : "UART1";
        }
    }
    const struct { int pin; const char *name; } ir[2] = {{m->irTxPin, "IR transmitter"}, {m->irRxPin, "IR receiver"}};
    for (int i = 0; i < 2; i++)
    {
        if (ir[i].pin < 0) continue;
        if (i ? !GPIO_IS_VALID_GPIO(ir[i].pin) || ir[1].pin == ir[0].pin : !GPIO_IS_VALID_OUTPUT_GPIO(ir[i].pin))
        {
            snprintf(err, sizeof(err), "%s: GPIO %d cannot be used", ir[i].name, ir[i].pin);
            return err;
        }
        for (int j = 0; j < n; j++)
            if (used[j].pin == ir[i].pin)
            {
                snprintf(err, sizeof(err), "%s: GPIO %d is used by %s", ir[i].name, ir[i].pin, used[j].name);
                return err;
            }
    }
#undef USE
    return NULL;
}
