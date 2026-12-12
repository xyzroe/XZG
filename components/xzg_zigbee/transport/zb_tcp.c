// tcp://host:port transport (BSD sockets: lwIP on ESP, POSIX on host)
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include "zb_port.h"
#include "zb_transport.h"

static const char *TAG = "zb_tcp";
static int s_fd = -1;
static zb_transport_stats_t s_stats; // file-scope: survives adapter re-init (resets only on reboot)

static esp_err_t zbt_open(const zb_transport_cfg_t *c)
{
    char host[64];
    const char *u = c->url;
    if (!u || strncmp(u, "tcp://", 6))
        return ESP_ERR_INVALID_ARG;
    u += 6;
    const char *colon = strrchr(u, ':');
    if (!colon || (size_t)(colon - u) >= sizeof(host))
        return ESP_ERR_INVALID_ARG;
    memcpy(host, u, colon - u);
    host[colon - u] = 0;
    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM}, *res = NULL;
    if (getaddrinfo(host, colon + 1, &hints, &res) || !res) {
        ZB_LOGE(TAG, "resolve %s failed", host);
        s_stats.errors++;
        return ESP_FAIL;
    }
    int fd = socket(res->ai_family, res->ai_socktype, 0);
    if (fd < 0) {
        freeaddrinfo(res);
        s_stats.errors++;
        return ESP_FAIL;
    }
    // connect with 5 s timeout
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int r = connect(fd, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    if (r < 0 && errno != EINPROGRESS) {
        close(fd);
        s_stats.errors++;
        return ESP_FAIL;
    }
    if (r < 0) {
        fd_set w;
        FD_ZERO(&w);
        FD_SET(fd, &w);
        struct timeval tv = {5, 0};
        int err = 0;
        socklen_t el = sizeof(err);
        if (select(fd + 1, NULL, &w, NULL, &tv) <= 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) || err) {
            ZB_LOGE(TAG, "connect %s timeout/error %d", c->url, err);
            close(fd);
            s_stats.errors++;
            return ESP_ERR_TIMEOUT;
        }
    }
    fcntl(fd, F_SETFL, fl);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
    s_fd = fd;
    s_stats.connects++;
    ZB_LOGI(TAG, "connected %s", c->url);
    return ESP_OK;
}

static int zbt_read(uint8_t *buf, size_t len, uint32_t ms)
{
    if (s_fd < 0)
        return -1;
    fd_set r;
    FD_ZERO(&r);
    FD_SET(s_fd, &r);
    struct timeval tv = {ms / 1000, (ms % 1000) * 1000};
    int n = select(s_fd + 1, &r, NULL, NULL, &tv);
    if (n == 0)
        return 0;
    if (n < 0)
        return errno == EINTR ? 0 : -1;
    n = recv(s_fd, buf, len, 0);
    if (n > 0)
        s_stats.rx_bytes += n;
    else if (n < 0)
        s_stats.errors++;
    return n > 0 ? n : -1;
}

static int zbt_write(const uint8_t *buf, size_t len)
{
    if (s_fd < 0)
        return -1;
    size_t o = 0;
    while (o < len) {
        int n = send(s_fd, buf + o, len - o, 0);
        if (n <= 0) {
            s_stats.errors++;
            return -1;
        }
        o += n;
    }
    s_stats.tx_bytes += len;
    return (int)o;
}

static void zbt_close(void)
{
    if (s_fd >= 0)
        close(s_fd);
    s_fd = -1;
}

static void zbt_stats(zb_transport_stats_t *out) { *out = s_stats; }

const zb_transport_t zb_transport_tcp = {"tcp", zbt_open, zbt_read, zbt_write, zbt_close, zbt_stats};

const zb_transport_t *zb_transport_for(const zb_transport_cfg_t *c)
{
    if (c->url && !strncmp(c->url, "tcp://", 6))
        return &zb_transport_tcp;
#ifndef ZB_HOST
    return &zb_transport_uart;
#else
    return NULL;
#endif
}
