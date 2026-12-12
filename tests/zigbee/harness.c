// Host harness: runs the real line-A stack (zstack driver + core + devdb + interview) against tcp://host:port.
// make harness && build/harness -u tcp://192.168.168.87:6638 -c 15 -d /tmp/zbh -p 180 -t 300
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "xzg_zigbee.h"
#include "zb_core.h"
#include "zb_port.h"
#include "zb_zclf.h"

void zb_port_set_root(const char *r);
extern int zb_log_level;

esp_err_t zb_lib_request(uint32_t hash, const char *manuf, const char *model) { (void)manuf; (void)model; (void)hash; return ESP_ERR_NOT_SUPPORTED; }

static void print_json(const char *pfx, cJSON *j)
{
    char *s = cJSON_PrintUnformatted(j);
    printf("%s %s\n", pfx, s);
    fflush(stdout);
    cJSON_free(s);
    cJSON_Delete(j);
}

void zb_hook_device_event(const zb_device_t *d, const char *event)
{
    char s[17];
    zb_ieee_str(d->ieee, s);
    printf("EVENT %s %s\n", event, s);
    if (strcmp(event, "left") && strcmp(event, "limitReached"))
        print_json("DEVICE", zb_dev_json(d, true));
}

void zb_hook_aps_rx(zb_device_t *d, const zb_evt_t *e)
{
    char hex[200] = "";
    for (int i = 0; i < e->len && i < 60; i++)
        sprintf(hex + 3 * i, "%02x ", e->data[i]);
    printf("APS %04x ep %u cluster %04x lqi %u: %s\n", d->nwk, e->src_ep, e->cluster, e->lqi, hex);
    fflush(stdout);
}

void zb_hook_status(void) {}

int main(int argc, char **argv)
{
    const char *url = "tcp://192.168.168.87:6638", *dir = "/tmp/zbhost";
    int ch = 0, permit = 0, total = 60, opt;
    bool force = false;
    while ((opt = getopt(argc, argv, "u:c:d:p:t:nv")) != -1) {
        switch (opt) {
        case 'u': url = optarg; break;
        case 'c': ch = atoi(optarg); break;
        case 'd': dir = optarg; break;
        case 'p': permit = atoi(optarg); break;
        case 't': total = atoi(optarg); break;
        case 'n': force = true; break;
        case 'v': zb_log_level = 'D'; break;
        default: fprintf(stderr, "usage: harness [-u url] [-c channel] [-d dir] [-p permit_s] [-t run_s] [-n new network] [-v]\n"); return 2;
        }
    }
    zb_port_set_root(dir);
    if (force)
        zb_core_force_new_network();
    xzg_zigbee_config_t cfg = {.adapter = ZB_ADP_ZSTACK, .transport = {.url = url, .baud = 115200}, .channel = (uint8_t)ch, .max_devices = 150};
    if (xzg_zigbee_start(&cfg) != ESP_OK)
        return 1;
    // wait for up
    int waited = 0;
    cJSON *st = NULL;
    for (; waited < 90; waited++) {
        sleep(1);
        st = xzg_zigbee_status_json();
        const cJSON *s = cJSON_GetObjectItem(st, "state");
        if (!strcmp(s->valuestring, "up") || !strcmp(s->valuestring, "error"))
            break;
        cJSON_Delete(st);
        st = NULL;
    }
    if (!st)
        st = xzg_zigbee_status_json();
    print_json("STATUS", st);
    print_json("DEVICES", zb_api_devices_json());
    if (permit)
        zb_permit_join(permit > 254 ? 254 : permit);
    for (int t = 0; t < total; t++) {
        sleep(1);
        if (permit > 254 && t > 0 && t % 240 == 0)
            zb_permit_join(254);
    }
    if (permit)
        zb_permit_join(0);
    sleep(1);
    print_json("STATUS", xzg_zigbee_status_json());
    print_json("DEVICES", zb_api_devices_json());
    return 0;
}
