#include "access.h"
#include "captive.h"
#include "config.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include <string.h>

extern SysVarsStruct vars;

#define PORTAL_IP 0xC0A80401 // 192.168.4.1
#define PORTAL_URL "http://192.168.4.1/"

static bool dns_running = false;
static bool portal_on = false;

static void dns_task(void *arg)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(53), .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (sock < 0 || bind(sock, (struct sockaddr *)&addr, sizeof(addr)) != 0)
    {
        ESP_LOGE(__func__, "DNS socket failed");
        if (sock >= 0)
        {
            close(sock);
        }
        dns_running = false;
        vTaskDelete(NULL);
        return;
    }
    struct timeval tv = {.tv_sec = 2};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    uint8_t buf[256];
    while (portal_on)
    {
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int n = recvfrom(sock, buf, sizeof(buf) - 16, 0, (struct sockaddr *)&from, &fl);
        if (n < 12 || (buf[2] & 0x80))
        {
            continue; // not a query
        }
        // walk the question name to find where it ends
        int p = 12;
        while (p < n && buf[p])
        {
            p += buf[p] + 1;
        }
        int qend = p + 5; // zero label + type + class
        if (qend > n)
        {
            continue;
        }
        uint16_t qtype = (buf[p + 1] << 8) | buf[p + 2];
        buf[2] = 0x81; // response, recursion desired
        buf[3] = 0x80; // recursion available
        buf[6] = 0;
        buf[7] = (qtype == 1) ? 1 : 0; // answer only for A, empty answer for the rest (AAAA, ...)
        buf[8] = buf[9] = buf[10] = buf[11] = 0;
        int len = qend;
        if (qtype == 1)
        {
            static const uint8_t ans[] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 30, 0, 4, 192, 168, 4, 1};
            memcpy(buf + len, ans, sizeof(ans));
            len += sizeof(ans);
        }
        sendto(sock, buf, len, 0, (struct sockaddr *)&from, fl);
    }
    close(sock);
    dns_running = false;
    if (portal_on) // started again while this task was ending
    {
        captive_dns_start();
    }
    vTaskDelete(NULL);
}

void captive_dns_start(void)
{
    portal_on = true;
    if (dns_running)
    {
        return;
    }
    dns_running = true;
    if (xTaskCreate(dns_task, "captive_dns", 3072, NULL, 4, NULL) != pdPASS)
    {
        dns_running = false;
    }
}

void captive_dns_stop(void)
{
    portal_on = false; // the task ends within 2 s
}

static esp_err_t probe_handler(httpd_req_t *req)
{
    if (!portal_on)
    {
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, NULL);
    }
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", PORTAL_URL);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, NULL, 0);
}

esp_err_t captive_register(httpd_handle_t server)
{
    // Android/ChromeOS, Apple, Windows, Firefox and generic probes
    static const char *uris[] = {"/generate_204", "/gen_204", "/hotspot-detect.html", "/library/test/success.html",
                                 "/connecttest.txt", "/ncsi.txt", "/redirect", "/canonical.html", "/success.txt", "/fwlink"};
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++)
    {
        httpd_uri_t u = {.uri = uris[i], .method = HTTP_GET, .handler = probe_handler};
        esp_err_t err = access_register_public(server, &u);
        if (err != ESP_OK)
        {
            return err;
        }
    }
    return ESP_OK;
}
