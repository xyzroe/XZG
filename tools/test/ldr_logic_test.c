// Host unit test: cc -I main -o /tmp/ldr_logic_test tools/test/ldr_logic_test.c && /tmp/ldr_logic_test
#undef NDEBUG
#include <assert.h>
#include "ldr_logic.h"

int main(void)
{
    ldr_cmd_t c = {.op = LDR_OP_APP_URL, .url = "https://github.com/x/y/releases/download/v1/a.bin", .size = 1234};
    assert(ldr_cmd_check(&c) == NULL);
    c.op = 0; assert(ldr_cmd_check(&c));
    c.op = LDR_OP_APP_FS_URL; assert(ldr_cmd_check(&c));   // the bridge writes these two itself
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

    // crash loop: 5 crash resets in a row; 60 s of uptime or a normal restart (= step without crash) start again
    ldr_crash_t k = {0xDEADBEEF, 77, 5};   // garbage
    for (int i = 0; i < LDR_CRASH_MAX - 1; i++) assert(!ldr_crash_step(&k, true));
    assert(ldr_crash_step(&k, true));
    for (int i = 0; i < LDR_CRASH_MAX - 1; i++) assert(!ldr_crash_step(&k, true));   // counts from 0 after giving up
    assert(!ldr_crash_step(&k, false) && k.count == 0);
    assert(!ldr_crash_step(&k, true) && k.count == 1);
    k.count = 4;   // damaged: inverse does not fit
    assert(!ldr_crash_step(&k, true) && k.count == 1);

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
