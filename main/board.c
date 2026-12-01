#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_log.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "zb_autodetect.h"
#include "eth.h"

static const char *TAG = "board";
static const char *candKey = "hw-cand";

void saveJsonToNvs(const char *key, const cJSON *json);
cJSON *loadJsonFromNvs(const char *key);

static const char *phyNames[] = {"LAN8720", "TLK110", "DP83848", "IP101", "RTL8201", "KSZ80XX", "GENERIC"};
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
    uart_defaults(&cfg->uart1, 6638);
    uart_defaults(&cfg->uart2, 6639);
    cfg->uart2.uartLink = OFF;
    cfg->mist.btnPin = cfg->mist.uartSelPin = cfg->mist.ledModePin = cfg->mist.ledPwrPin = cfg->mist.oneWirePin = GPIO_NUM_NC;
    cfg->mist.btnPlr = cfg->mist.uartSelPlr = cfg->mist.ledModePlr = cfg->mist.ledPwrPlr = 1;
}

static void uart_from_json(UartConfig *u, const cJSON *obj)
{
    if (!cJSON_IsObject(obj))
    {
        return;
    }
    u->txPin = jint(obj, "tx", u->txPin);
    u->rxPin = jint(obj, "rx", u->rxPin);
    u->rstPin = jint(obj, "rst", u->rstPin);
    u->bslPin = jint(obj, "bsl", u->bslPin);
    u->rtsPin = jint(obj, "rts", u->rtsPin);
    u->ctsPin = jint(obj, "cts", u->ctsPin);
    u->baudRate = jint(obj, "baud", u->baudRate);
    u->dataBits = jint(obj, "dataBits", u->dataBits);
    u->parity = jint(obj, "parity", u->parity);
    u->stopBits = jint(obj, "stopBits", u->stopBits);
    u->flowCtrl = jint(obj, "flowCtrl", u->flowCtrl);
    u->tcpPort = jint(obj, "tcpPort", u->tcpPort);
    u->uartLink = jint(obj, "link", u->uartLink);
    int role = jint(obj, "role", u->uartRole);
    u->uartRole = (role >= 0 && role < UART_ROLE_MAX) ? (uart_role_t)role : UART_ROLE_RAW; // stale value -> raw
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
        cfg->mist.btnPin = jint(misc, "btn", GPIO_NUM_NC);
        cfg->mist.btnPlr = jint(misc, "btnPlr", 1);
        cfg->mist.uartSelPin = jint(misc, "uartSel", GPIO_NUM_NC);
        cfg->mist.uartSelPlr = jint(misc, "uartSelPlr", 1);
        cfg->mist.ledModePin = jint(misc, "ledMode", GPIO_NUM_NC);
        cfg->mist.ledModePlr = jint(misc, "ledModePlr", 1);
        cfg->mist.ledPwrPin = jint(misc, "ledPwr", GPIO_NUM_NC);
        cfg->mist.ledPwrPlr = jint(misc, "ledPwrPlr", 1);
        cfg->mist.oneWirePin = jint(misc, "oneWire", GPIO_NUM_NC);
    }
}

static cJSON *uart_to_json(const UartConfig *u)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "tx", u->txPin);
    cJSON_AddNumberToObject(o, "rx", u->rxPin);
    cJSON_AddNumberToObject(o, "rst", u->rstPin);
    cJSON_AddNumberToObject(o, "bsl", u->bslPin);
    cJSON_AddNumberToObject(o, "rts", u->rtsPin);
    cJSON_AddNumberToObject(o, "cts", u->ctsPin);
    cJSON_AddNumberToObject(o, "baud", u->baudRate);
    cJSON_AddNumberToObject(o, "dataBits", u->dataBits);
    cJSON_AddNumberToObject(o, "parity", u->parity);
    cJSON_AddNumberToObject(o, "stopBits", u->stopBits);
    cJSON_AddNumberToObject(o, "flowCtrl", u->flowCtrl);
    cJSON_AddNumberToObject(o, "tcpPort", u->tcpPort);
    cJSON_AddNumberToObject(o, "link", u->uartLink);
    cJSON_AddNumberToObject(o, "role", u->uartRole);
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
        cJSON_AddNumberToObject(eth, "mdc", cfg->eth.mdcPin);
        cJSON_AddNumberToObject(eth, "mdio", cfg->eth.mdiPin);
        cJSON_AddStringToObject(eth, "clk", board_clk_name(cfg->eth.clkMode));
    }

    cJSON_AddItemToObject(obj, "uart1", uart_to_json(&cfg->uart1));
    cJSON_AddItemToObject(obj, "uart2", uart_to_json(&cfg->uart2));

    cJSON *misc = cJSON_AddObjectToObject(obj, "misc");
    cJSON_AddNumberToObject(misc, "btn", cfg->mist.btnPin);
    cJSON_AddNumberToObject(misc, "btnPlr", cfg->mist.btnPlr);
    cJSON_AddNumberToObject(misc, "uartSel", cfg->mist.uartSelPin);
    cJSON_AddNumberToObject(misc, "uartSelPlr", cfg->mist.uartSelPlr);
    cJSON_AddNumberToObject(misc, "ledMode", cfg->mist.ledModePin);
    cJSON_AddNumberToObject(misc, "ledModePlr", cfg->mist.ledModePlr);
    cJSON_AddNumberToObject(misc, "ledPwr", cfg->mist.ledPwrPin);
    cJSON_AddNumberToObject(misc, "ledPwrPlr", cfg->mist.ledPwrPlr);
    cJSON_AddNumberToObject(misc, "oneWire", cfg->mist.oneWirePin);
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
           a->mdiPin == b->mdiPin && a->clkMode == b->clkMode;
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

void board_detect(ThisConfigStruct *cfg)
{
    cJSON *root = boards_load();
    cJSON *cands = cJSON_CreateArray();
    const cJSON *first = NULL;
    uart_role_t detected_role = UART_ROLE_RAW;
    int first_rst = -1, first_bsl = -1;

    if (root)
    {
        EthConfig variants[MAX_ETH_VARIANTS];
        bool result[MAX_ETH_VARIANTS];
        int varCnt = collect_eth_variants(root, variants);
        for (int i = 0; i < varCnt; i++)
        {
            result[i] = eth_probe(&variants[i]) == ESP_OK;
            power_off_variant(&variants[i]);
            ESP_LOGI(TAG, "ETH %s addr %d pwr %d clk %s -> %s", board_phy_name(variants[i].phyType), variants[i].addr,
                     variants[i].pwrPin, board_clk_name(variants[i].clkMode), result[i] ? "OK" : "no");
        }
        release_pwr_pins(variants, varCnt);

        // Pass 1: ETH + button candidates. Boards without Ethernet are only considered when the radio answers.
        typedef struct { const cJSON *b; char name[32]; int tx, rx, rst, bsl; uart_role_t want; bool noEth; } cand_t;
        cand_t *cl = calloc(40, sizeof(cand_t)); // heap: the main task stack is small
        if (!cl)
        {
            goto done;
        }
        int cc = 0;
        const cJSON *b;
        cJSON_ArrayForEach(b, cJSON_GetObjectItem(root, "boards"))
        {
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
                    ESP_LOGI(TAG, "%s: button pin %d check failed", c.board, c.mist.btnPin);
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
                cl[cc].want = c.uart1.uartRole; // explicit "role" in boards.json, else RAW (= any)
                cl[cc].noEth = noEth;
                cc++;
            }
        }

        // Pass 2: Zigbee radio on the board's UART pins (ZNP / EZSP). Same pin pair = one probe.
        int *ptx = calloc(40, sizeof(int)), *prx = calloc(40, sizeof(int));
        uart_role_t *prole = calloc(40, sizeof(uart_role_t)), *pwant = calloc(40, sizeof(uart_role_t));
        if (!ptx || !prx || !prole || !pwant)
        {
            free(ptx);
            free(prx);
            free(prole);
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
                prole[pc] = zb_autodetect_role(cl[i].tx, cl[i].rx, cl[i].rst, cl[i].bsl, cl[i].want);
                pc++;
            }
            anyRadio |= prole[k] != UART_ROLE_RAW;
        }
        for (int i = 0; i < cc; i++)
        {
            int k = 0;
            while (!(ptx[k] == cl[i].tx && prx[k] == cl[i].rx && pwant[k] == cl[i].want))
            {
                k++;
            }
            uart_role_t got = prole[k];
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
                ESP_LOGI(TAG, "%s: dropped by Zigbee check (radio role %d, expected %d)", cl[i].name, got, cl[i].want);
                continue;
            }
            ESP_LOGI(TAG, "Candidate: %s (radio role %d)", cl[i].name, got);
            cJSON_AddItemToArray(cands, cJSON_CreateString(cl[i].name));
            if (!first)
            {
                first = cl[i].b;
                detected_role = got;
                first_rst = cl[i].rst;
                first_bsl = cl[i].bsl;
            }
        }
        free(ptx);
        free(prx);
        free(prole);
        free(pwant);
        free(cl);
        if (first && detected_role == UART_ROLE_ZSTACK)
        {
            zb_autodetect_restore(first_rst, first_bsl);
        }
    }
done:

    int cnt = cJSON_GetArraySize(cands);
    uint8_t tempOffset = cfg->tempOffset;
    board_cfg_defaults(cfg);
    cfg->tempOffset = tempOffset;
    if (cnt > 0)
    {
        board_cfg_from_json(cfg, first);
        if (detected_role != UART_ROLE_RAW)
        {
            cfg->uart1.uartRole = detected_role;
        }
        cfg->status = cnt == 1 ? HW_AUTO : HW_CONFIRM;
    }
    else
    {
        strlcpy(cfg->board, "Unknown", sizeof(cfg->board));
        cfg->status = HW_MANUAL;
    }
    ESP_LOGW(TAG, "Detect result: %d candidate(s), using '%s', status %d", cnt, cfg->board, cfg->status);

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
