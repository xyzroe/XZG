// Host unit test: cc -I main -o /tmp/ldr_logic_test tools/test/ldr_logic_test.c && /tmp/ldr_logic_test
#undef NDEBUG
#include <assert.h>
#include "ldr_logic.h"

int main(void)
{
    ldr_cmd_t c = {.op = LDR_OP_APP_URL, .url = "https://github.com/x/y/releases/download/v1/a.bin", .size = 1234};
    assert(ldr_cmd_check(&c) == NULL);
    c.op = 0; assert(ldr_cmd_check(&c));
    c.op = LDR_OP_APP_FS_URL; assert(ldr_cmd_check(&c));   // op 6 needs the web FS URL too
    strcpy(c.fsurl, "https://github.com/x/y/releases/download/v1/fs.bin"); assert(ldr_cmd_check(&c) == NULL);
    strcpy(c.fsurl, "ftp://x"); assert(ldr_cmd_check(&c));
    strcpy(c.fsurl, "https://a/b c"); assert(ldr_cmd_check(&c));
    strcpy(c.fsurl, "https://a/fs.bin"); c.op = LDR_OP_APP_URL; assert(ldr_cmd_check(&c));   // fs url only with op 6
    c.fsurl[0] = 0; assert(ldr_cmd_check(&c) == NULL);
    c.op = LDR_OP_CERTS_URL; assert(ldr_cmd_check(&c));
    c.op = LDR_OP_FS_URL; strcpy(c.url, "ftp://x"); assert(ldr_cmd_check(&c));
    strcpy(c.url, "http://a b"); assert(ldr_cmd_check(&c));
    c.url[0] = 0; assert(ldr_cmd_check(&c));
    c.op = LDR_OP_APP_UPLOAD; assert(ldr_cmd_check(&c) == NULL);
    strcpy(c.url, "http://x"); assert(ldr_cmd_check(&c));   // upload ops carry no url
    assert(ldr_proto_ok(1, 1) && !ldr_proto_ok(2, 1) && !ldr_proto_ok(0, 1));

    c.url[0] = 0; c.op = LDR_OP_RECOVER; assert(ldr_cmd_check(&c) == NULL);
    c.op = LDR_OP_APP_UPLOAD;
    strcpy(c.tok, "0123456789abcdef0123456789abcdef"); assert(ldr_cmd_check(&c) == NULL);
    c.tok[31] = 0; assert(ldr_cmd_check(&c));
    strcpy(c.tok, "0123456789ABCDEF0123456789abcdef"); assert(ldr_cmd_check(&c));

    // POST /app/boot
    const char *H = "192.168.1.5";
    assert(ldr_boot_req_check(H, NULL, NULL) && ldr_boot_req_check(H, "http://192.168.1.5", NULL));   // a probe, a form
    assert(ldr_boot_req_check(H, NULL, "") && ldr_boot_req_check(H, NULL, "yes") && ldr_boot_req_check(H, NULL, "loader2"));
    assert(!ldr_boot_req_check(H, NULL, "loader") && !ldr_boot_req_check(NULL, NULL, "loader"));      // a script
    assert(!ldr_boot_req_check(H, "http://192.168.1.5", "loader") && !ldr_boot_req_check("XZG.local:80", "http://xzg.local", "loader"));
    assert(!ldr_boot_req_check("a:8080", "http://a:8080", "loader") && !ldr_boot_req_check("a", "https://a:443", "loader"));
    static const char *const bad[] = {"", "null", "http://", "http://192.168.1.50", "http://192.168.1", "http://evil", "http://192.168.1.5.evil",
                                      "http://192.168.1.5:8080", "ftp://192.168.1.5", "192.168.1.5", "http://192.168.1.5/"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) assert(ldr_boot_req_check(H, bad[i], "loader"));
    assert(ldr_boot_req_check(NULL, "http://a", "loader") && ldr_boot_req_check("", "http://", "loader"));

    // crash loop: 5 crash resets of one build, whenever they come. The app erases the value (= 0) after 10 minutes of uptime
    const uint32_t B = 0xA1B2C300u, O = 0x11223300u;
    bool up;
    uint32_t v = 0;
    for (int i = 1; i < LDR_CRASH_MAX; i++) { v = ldr_crash_step(v, B, true, &up); assert(!up && v == (B | i)); }
    assert(ldr_crash_step(v, B, true, &up) == 0 && up);   // gives up and starts again from 0
    // restarts and power cycles between the crashes change nothing
    v = 0;
    for (int i = 1; i <= LDR_CRASH_MAX; i++) {
        v = ldr_crash_step(v, B, true, &up);
        assert(up == (i == LDR_CRASH_MAX));
        for (int k = 0; k < 3 && !up; k++) { assert(ldr_crash_step(v, B, false, &up) == v && !up); }
    }
    for (int i = 0; i < 20; i++) assert(ldr_crash_step(0, B, false, &up) == 0 && !up);   // restarts alone never give up
    assert(ldr_crash_step(O | 4, B, true, &up) == (B | 1) && !up);    // another build was counted: starts at 0
    assert(ldr_crash_step(O | 4, B, false, &up) == 0 && !up);
    assert(ldr_crash_step(B | 200, B, false, &up) == 0 && up);        // damaged value ends in the loader once, not in a loop

    // simulation: a build that crashes after `life` seconds gives up unless it lives to LDR_CRASH_UP_S
    static const int life[] = {1, 45, 59, 61, 120, 300, 599, 600, 3600};
    for (unsigned k = 0; k < sizeof life / sizeof life[0]; k++) {
        int starts = 0;
        v = 0;
        for (up = false; starts < 50 && !up; starts++) {
            v = ldr_crash_step(v, B, starts > 0, &up);
            if (life[k] >= LDR_CRASH_UP_S) v = 0;
        }
        assert(up == (life[k] < 600) && starts == (up ? LDR_CRASH_MAX + 1 : 50));
    }

    char b[320];
    ldr_result_t r = {.state = LDR_ST_NONE};
    ldr_status_json(&r, b, sizeof b);
    assert(strstr(b, "\"phase\":\"unsupported\""));
    r.supported = true;
    ldr_status_json(&r, b, sizeof b);
    assert(strstr(b, "\"phase\":\"idle\""));
    r.present = true; r.state = LDR_ST_FAILED; r.err = -1; r.tries = 3; strcpy(r.msg, "bad \"sha\"\n"); strcpy(r.lver, "v2");
    ldr_status_json(&r, b, sizeof b);
    assert(strstr(b, "\"phase\":\"failed\"") && strstr(b, "\"err\":-1") && strstr(b, "\"msg\":\"bad sha\"") && strstr(b, "\"loader_ver\":\"v2\""));
    r.state = LDR_ST_OK;
    ldr_status_json(&r, b, sizeof b);
    assert(strstr(b, "\"phase\":\"ok\",\"pct\":100"));
    puts("ldr_logic_test: all passed");
    return 0;
}
