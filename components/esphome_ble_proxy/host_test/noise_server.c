/* Tiny Noise API test server: noise_server <port> <base64-psk-hex-as-64-hex-chars>
 * Handles one connection: handshake, then Ping(7)->Pong(8), DeviceInfo(9)->(10) + server-sent Ping(7). */
#include "../src/noise.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int rd(int fd, uint8_t *b, size_t n) {
    while (n) { ssize_t r = read(fd, b, n); if (r <= 0) return -1; b += r; n -= (size_t)r; }
    return 0;
}
static int wr(int fd, const uint8_t *b, size_t n) {
    while (n) { ssize_t r = write(fd, b, n); if (r <= 0) return -1; b += r; n -= (size_t)r; }
    return 0;
}
/* read one noise frame; returns payload length or -1 */
static int rframe(int fd, uint8_t *pl, size_t cap) {
    uint8_t h[3];
    if (rd(fd, h, 3) || h[0] != 1) return -1;
    size_t l = ((size_t)h[1] << 8) | h[2];
    if (l > cap || rd(fd, pl, l)) return -1;
    return (int)l;
}
static int hexv(char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; }

int main(int argc, char **argv) {
    if (argc < 3 || strlen(argv[2]) != 64) return 2;
    uint8_t psk[32], buf[2048], out[2048], body[1100];
    for (int i = 0; i < 32; i++) psk[i] = (uint8_t)(hexv(argv[2][2 * i]) << 4 | hexv(argv[2][2 * i + 1]));
    int ls = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = htons((uint16_t)atoi(argv[1]));
    if (bind(ls, (struct sockaddr *)&a, sizeof a) || listen(ls, 1)) { perror("bind"); return 1; }
    fprintf(stderr, "listening\n");
    int fd = accept(ls, NULL, NULL);
    noise_t n;
    noise_session_init(&n, &noise_crypto_openssl, psk);
    int l = rframe(fd, buf, sizeof buf);              /* client hello: empty */
    if (l != 0) return 3;
    int sl = noise_server_hello(&n, "testnode", "AA:BB:CC:DD:EE:FF", out, sizeof out);
    wr(fd, out, (size_t)sl);
    l = rframe(fd, buf, sizeof buf);
    int err, ol = noise_handshake(&n, buf, (size_t)l, out, sizeof out, &err);
    if (ol > 0) wr(fd, out, (size_t)ol);
    if (err || !noise_ready(&n)) { fprintf(stderr, "handshake failed %d\n", err); return 4; }
    for (;;) {
        l = rframe(fd, buf, sizeof buf);
        if (l < 0) break;
        uint16_t t; size_t bl;
        if (noise_decrypt_frame(&n, buf, (size_t)l, &t, body, sizeof body, &bl)) { fprintf(stderr, "decrypt fail\n"); break; }
        if (t == 7) { int k = noise_encrypt_frame(&n, 8, NULL, 0, out, sizeof out); wr(fd, out, (size_t)k); }
        else if (t == 9) {
            static const uint8_t di[] = {0x12, 8, 't','e','s','t','n','o','d','e', 0x1a, 17, 'A','A',':','B','B',':','C','C',':','D','D',':','E','E',':','F','F'};
            int k = noise_encrypt_frame(&n, 10, di, sizeof di, out, sizeof out); wr(fd, out, (size_t)k);
            k = noise_encrypt_frame(&n, 7, NULL, 0, out, sizeof out); wr(fd, out, (size_t)k);
        } else if (t == 1000) { /* echo large body */
            int k = noise_encrypt_frame(&n, 1001, body, bl, out, sizeof out); wr(fd, out, (size_t)k);
        }
    }
    close(fd);
    return 0;
}
