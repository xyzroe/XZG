// Imported hw-config + boards.json -> board name/status/candidates. Pure (cJSON only), host-tested.
#include "legacy_import.h"
#include <string.h>

// pin equal when both sides absent/-1 or same number
static int pin_eq(const cJSON *a, const cJSON *b, const char *k)
{
    const cJSON *x = a ? cJSON_GetObjectItem(a, k) : NULL, *y = b ? cJSON_GetObjectItem(b, k) : NULL;
    int vx = cJSON_IsNumber(x) ? (int)x->valuedouble : -1, vy = cJSON_IsNumber(y) ? (int)y->valuedouble : -1;
    return vx == vy;
}

static int group_eq(const cJSON *hw, const cJSON *b, const char *grp, const char *const *keys)
{
    const cJSON *h = cJSON_GetObjectItem(hw, grp), *g = cJSON_GetObjectItem(b, grp);
    for (; *keys; keys++) if (!pin_eq(h, g, *keys)) return 0;
    return 1;
}

static int board_matches(const cJSON *hw, const cJSON *b)
{
    static const char *const eth[] = {"addr", "pwr", "mdc", "mdio", NULL}, *const uart[] = {"tx", "rx", "rst", "bsl", NULL},
                             *const misc[] = {"btn", "uartSel", "ledMode", "ledPwr", NULL};
    const cJSON *be = cJSON_GetObjectItem(b, "eth"), *he = cJSON_GetObjectItem(hw, "eth");
    if (be) {   // board has Ethernet: phy + clk + pins must match
        const cJSON *p1 = cJSON_GetObjectItem(be, "phy"), *p2 = cJSON_GetObjectItem(he, "phy");
        const cJSON *c1 = cJSON_GetObjectItem(be, "clk"), *c2 = cJSON_GetObjectItem(he, "clk");
        if (!cJSON_IsString(p1) || !cJSON_IsString(p2) || strcmp(p1->valuestring, p2->valuestring)) return 0;
        if (cJSON_IsString(c1) && (!cJSON_IsString(c2) || strcmp(c1->valuestring, c2->valuestring))) return 0;
        if (!group_eq(hw, b, "eth", eth)) return 0;
    } else if (!pin_eq(he, NULL, "mdc")) return 0;   // board without Ethernet but imported config has MDC
    return group_eq(hw, b, "uart1", uart) && group_eq(hw, b, "misc", misc);
}

static void copy_str(cJSON *dst, const cJSON *src, const char *k)
{
    const cJSON *s = cJSON_GetObjectItem(src, k);
    if (cJSON_IsString(s)) { cJSON_DeleteItemFromObject(dst, k); cJSON_AddStringToObject(dst, k, s->valuestring); }
}

static void take_board(cJSON *hw, const cJSON *b)
{
    copy_str(hw, b, "name"); copy_str(hw, b, "vendor"); copy_str(hw, b, "logo"); copy_str(hw, b, "css");
}

// known name -> HW_USER(4); else boards with identical pins: 1 -> HW_AUTO(1), >1 -> HW_CONFIRM(2) (first applied);
// none -> HW_MANUAL(3) unchanged. Returns the candidate name array (caller frees) or NULL when not needed.
cJSON *legacy_hw_resolve(cJSON *hw, const cJSON *boards_root)
{
    const cJSON *list = boards_root ? cJSON_GetObjectItem(boards_root, "boards") : NULL, *b;
    const cJSON *nm = hw ? cJSON_GetObjectItem(hw, "name") : NULL;
    if (!list || !cJSON_IsString(nm)) return NULL;
    cJSON_ArrayForEach(b, list) {
        const cJSON *n = cJSON_GetObjectItem(b, "name");
        if (cJSON_IsString(n) && !strcmp(n->valuestring, nm->valuestring)) {
            take_board(hw, b);
            cJSON_ReplaceItemInObject(hw, "status", cJSON_CreateNumber(4));
            return NULL;
        }
    }
    cJSON *c = cJSON_CreateArray();
    const cJSON *first = NULL;
    cJSON_ArrayForEach(b, list) {
        if (!board_matches(hw, b)) continue;
        if (!first) first = b;
        cJSON_AddItemToArray(c, cJSON_CreateString(cJSON_GetObjectItem(b, "name")->valuestring));
    }
    int n = cJSON_GetArraySize(c);
    if (!n) { cJSON_Delete(c); return NULL; }
    take_board(hw, first);
    cJSON_ReplaceItemInObject(hw, "status", cJSON_CreateNumber(n == 1 ? 1 : 2));
    return c;
}
