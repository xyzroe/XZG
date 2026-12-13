// Host harness: runs the real line-A stack (zstack or ezsp driver (-a ezsp) + core + devdb + interview) against tcp://host:port.
// make harness && build/harness -u tcp://192.168.168.87:6638 -c 15 -d /tmp/zbh -p 180 -t 300
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "xzg_zigbee.h"
#include "zb_core.h"
#include "zb_port.h"
#include "zb_trace.h"
#include "zb_zclf.h"

void zb_port_set_root(const char *r);
extern int zb_log_level;

#include "zb_mqtt.h"
#include <sys/time.h>

// MQTT transport of the harness: prints every publish ("MQTT <topic> <payload>"); -m feeds stdin lines
// "<topic> <payload>" back as received messages.
static int h_pub(const char *t, const char *d, int len, int qos, int retain)
{
    printf("MQTT %s%s %.*s\n", t, retain ? " (r)" : "", len ? len : (int)strlen(d), d);
    fflush(stdout);
    return 0;
}
static int h_sub(const char *t, int qos) { (void)qos; printf("MQTT-SUB %s\n", t); return 0; }
static const char *h_base(void) { return "XZG-test"; }
static uint32_t h_now(void) { struct timeval tv; gettimeofday(&tv, NULL); return tv.tv_sec * 1000u + tv.tv_usec / 1000u; }
static const zb_mqtt_io_t s_io = {.pub = h_pub, .sub = h_sub, .base = h_base, .now_ms = h_now};

#ifdef UNUSED_PRINT
#endif
static void print_json(const char *pfx, cJSON *j)
{
    char *s = cJSON_PrintUnformatted(j);
    printf("%s %s\n", pfx, s);
    fflush(stdout);
    cJSON_free(s);
    cJSON_Delete(j);
}



int main(int argc, char **argv)
{
    const char *url = "tcp://192.168.168.87:6638", *dir = "/tmp/zbhost";
    const char *lib = NULL, *setcmd = NULL;
    int ch = 0, permit = 0, total = 60, opt;
    bool force = false;
    const char *adapter = "zstack";
    while ((opt = getopt(argc, argv, "u:c:d:p:t:l:s:a:nv")) != -1) {
        switch (opt) {
        case 'u': url = optarg; break;
        case 'c': ch = atoi(optarg); break;
        case 'd': dir = optarg; break;
        case 'p': permit = atoi(optarg); break;
        case 't': total = atoi(optarg); break;
        case 'n': force = true; break;
        case 'v': zb_log_level = 'D'; break;
        case 'l': lib = optarg; break;
        case 'a': adapter = optarg; break;
        case 's': setcmd = optarg; break;
        default: fprintf(stderr, "usage: harness [-u url] [-c channel] [-d dir] [-p permit_s] [-t run_s] [-a zstack|ezsp] [-n new network] [-v]\n"); return 2;
        }
    }
    zb_port_set_root(dir);
    if (zb_log_level == 'D')
        zb_trace_set(ZB_TR_FRAMES, false); // -v: frames
    if (force)
        zb_core_force_new_network();
    xzg_zigbee_config_t cfg = {.adapter = !strcmp(adapter, "ezsp") ? ZB_ADP_EZSP : ZB_ADP_ZSTACK, .transport = {.url = url, .baud = 115200}, .channel = (uint8_t)ch, .max_devices = 150, .lib_url = lib};
    zb_mqtt_set_io(&s_io);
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
    zb_mqtt_on_connect();
    for (int t = 0; t < total; t++) {
        sleep(1);
        if (setcmd && t == total / 2) { // "-s <ieee>/set={json}"  or  "-s cmd/permitJoin={json}"
            char topic[128];
            const char *eq = strchr(setcmd, '=');
            snprintf(topic, sizeof(topic), "XZG-test/zigbee/%.*s", (int)(eq - setcmd), setcmd);
            printf("INJECT %s %s\n", topic, eq + 1);
            zb_mqtt_on_data(topic, strlen(topic), eq + 1, strlen(eq + 1));
        }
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
void zb_sse_send(const char *event, const char *json) { printf("SSE %s %s\n", event, json); }
