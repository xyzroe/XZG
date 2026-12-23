// Host unit test: cc -I main -o /tmp/fwupdate_logic_test tools/test/fwupdate_logic_test.c && /tmp/fwupdate_logic_test
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include "fwupdate_logic.h"

int main(void)
{
    assert(fwul_repo_valid("xyzroe/XZG_esp-idf", 48));
    assert(!fwul_repo_valid(NULL, 48) && !fwul_repo_valid("", 48) && !fwul_repo_valid("abc", 48));
    assert(!fwul_repo_valid("/b", 48) && !fwul_repo_valid("a/", 48) && !fwul_repo_valid("a/b/c", 48));
    assert(!fwul_repo_valid("a/b?x", 48) && !fwul_repo_valid("a b/c", 48) && !fwul_repo_valid("abc/def", 7) && fwul_repo_valid("abc/def", 8));
    assert(fwul_tag_valid("v20261202-abc1234", 40) && !fwul_tag_valid("v20261202-abc1234-dirty", 40));
    assert(fwul_tag_valid("20261215", 40) && fwul_tag_valid("20261215.1", 40) && fwul_tag_valid("nightly", 40));
    assert(!fwul_tag_valid("", 40) && !fwul_tag_valid("x1", 40) && !fwul_tag_valid("v1/../x", 40));
    assert(fwul_rev_valid("1a2b3c4") && !fwul_rev_valid("1a2b3c4-dirty") && !fwul_rev_valid("nogit") && !fwul_rev_valid(""));
    uint8_t h[32];
    const char *hex = "00ff10Ab000000000000000000000000000000000000000000000000000000e7";
    assert(fwul_sha_parse(hex, h) && h[0] == 0 && h[1] == 0xff && h[2] == 0x10 && h[3] == 0xab && h[31] == 0xe7);
    assert(!fwul_sha_parse("00", h) && !fwul_sha_parse(NULL, h));
    assert(!fwul_sha_parse("g0ff10ab000000000000000000000000000000000000000000000000000000e7", h));
    assert(fwul_newer(11, "v2", 10, "v1") && !fwul_newer(10, "v2", 10, "v1") && !fwul_newer(9, "v2", 10, "v1"));
    assert(fwul_newer(5, "v2", 0, "v1") && !fwul_newer(5, "v1", 0, "v1"));
    assert(fwul_file_valid("xzg-esp32s3-16mb-20261215.1-fs.bin", 64) && fwul_file_valid("XZG_esp-idf.bin", 64));
    assert(!fwul_file_valid(NULL, 64) && !fwul_file_valid("", 64) && !fwul_file_valid("../x.bin", 64) && !fwul_file_valid("a/b.bin", 64));
    assert(!fwul_file_valid("a?b", 64) && !fwul_file_valid("abcd", 4) && fwul_file_valid("abcd", 5));
    assert(fwul_auto_ok(20, 0, 10) && fwul_auto_ok(20, 15, 10) && !fwul_auto_ok(20, 20, 10) && fwul_auto_ok(20, 20, 20));
    char b[5];
    fwul_copy_utf8(b, "ab\xd0\x96\xd0\x96", sizeof(b));
    assert(strcmp(b, "ab\xd0\x96") == 0);
    fwul_copy_utf8(b, "abc\xd0\x96", sizeof(b));
    assert(strcmp(b, "abc") == 0);
    assert(fwul_backoff_s(0) == 60 && fwul_backoff_s(1) == 60 && fwul_backoff_s(2) == 120 && fwul_backoff_s(6) == 1920 && fwul_backoff_s(99) == 3600);
    puts("fwupdate_logic_test: all passed");
    return 0;
}
